// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <algorithm>
#include <cstdio>
#include <string>
#include <utility>
#include "fake_serial_port.h"

extern "C" {
#include "blisp_sha256.h"
}

static constexpr uint32_t kMaxRequest = 4096;
static constexpr uint32_t kBlockSize = 64 * 1024;
static constexpr size_t kMaxAttempts = 5;

static std::vector<std::pair<uint32_t, uint32_t>> progress;

static void record_progress(uint32_t current_value, uint32_t max_value) {
  progress.emplace_back(current_value, max_value);
}

// Include the page number so a repeated page fails verification.
static uint8_t flash_byte(uint32_t address) {
  return static_cast<uint8_t>(address ^ (address >> 8) * 7 ^ (address >> 16));
}

static Bytes flash_contents(uint32_t address, uint32_t size) {
  Bytes contents(size);
  for (uint32_t i = 0; i < size; i++) {
    contents[i] = flash_byte(address + i);
  }
  return contents;
}

class FlashRead : public ::testing::Test {
 protected:
  void SetUp() override {
    progress.clear();
    output = std::tmpfile();
    ASSERT_NE(output, nullptr);
  }

  void TearDown() override {
    if (output != nullptr) {
      std::fclose(output);
    }
  }

  void serve_flash(uint32_t max_size) {
    serve_reads([max_size](uint32_t address, uint32_t size) {
      return ok_response(flash_contents(address, std::min(size, max_size)));
    });
  }

  // Hash the reference data independently of faults in the read replies.
  void serve_reads(std::function<Bytes(uint32_t, uint32_t)> on_read) {
    port.on_command = [this, on_read](const SentCommand& command) -> Bytes {
      if (command.id == BLISP_CMD_XIP_READ_START ||
          command.id == BLISP_CMD_XIP_READ_FINISH) {
        return ok_response();
      }
      if (command.id == BLISP_CMD_GET_BOOTINFO) {
        return ok_response(Bytes(24, 0));
      }
      uint32_t address = read_u32(command.payload, 0);
      uint32_t size = read_u32(command.payload, 4);
      if (command.id == BLISP_CMD_FLASH_XIP_READSHA) {
        return ok_response(sha256(flash_contents(address, size)));
      }
      reads.push_back(command);
      return on_read(address, size);
    };
  }

  static Bytes sha256(const Bytes& data) {
    Bytes digest(BLISP_SHA256_SIZE);
    struct blisp_sha256 sha;
    blisp_sha256_init(&sha);
    blisp_sha256_update(&sha, data.data(), data.size());
    blisp_sha256_finish(&sha, digest.data());
    return digest;
  }

  Bytes output_contents() {
    Bytes contents;
    std::rewind(output);
    for (int c = std::fgetc(output); c != EOF; c = std::fgetc(output)) {
      contents.push_back(static_cast<uint8_t>(c));
    }
    return contents;
  }

  void expect_request(size_t index, uint32_t address, uint32_t size) {
    ASSERT_LT(index, reads.size());
    const SentCommand& command = reads[index];
    EXPECT_EQ(command.id, BLISP_CMD_FLASH_READ);
    ASSERT_EQ(command.payload.size(), 8u);
    EXPECT_EQ(read_u32(command.payload, 0), address);
    EXPECT_EQ(read_u32(command.payload, 4), size);
  }

  FakeSerialPort port;
  struct blisp_device device = open_fake_device(port, blisp_chip_bl808);
  FILE* output = nullptr;
  std::vector<SentCommand> reads;
};

TEST_F(FlashRead, EncodesRequest) {
  serve_flash(kMaxRequest);
  uint8_t buffer[0x100];
  uint32_t bytes_read = 0;
  ASSERT_EQ(blisp_device_flash_read(&device, 0x12345678, buffer, sizeof(buffer),
                                    &bytes_read),
            BLISP_OK);
  ASSERT_EQ(port.commands.size(), 1u);
  EXPECT_EQ(port.commands[0].id, 0x32);
  EXPECT_EQ(port.commands[0].payload,
            (Bytes{0x78, 0x56, 0x34, 0x12, 0x00, 0x01, 0x00, 0x00}));
  // Low byte of the sum of the length field (8) and the payload
  EXPECT_EQ(port.commands[0].checksum, 0x1D);
  EXPECT_EQ(bytes_read, sizeof(buffer));
  EXPECT_EQ(Bytes(buffer, buffer + bytes_read),
            flash_contents(0x12345678, sizeof(buffer)));
}

TEST_F(FlashRead, LimitsSingleRequest) {
  serve_flash(UINT16_MAX);
  Bytes buffer(kMaxRequest + 1, 0xEE);
  uint32_t bytes_read = 0;
  ASSERT_EQ(blisp_device_flash_read(&device, 0, buffer.data(),
                                    static_cast<uint32_t>(buffer.size()),
                                    &bytes_read),
            BLISP_OK);
  expect_request(0, 0, kMaxRequest);
  EXPECT_EQ(bytes_read, kMaxRequest);
  EXPECT_EQ(buffer.back(), 0xEE);
}

TEST_F(FlashRead, ReportsShortReadToCaller) {
  serve_flash(10);
  uint8_t buffer[16];
  std::fill(std::begin(buffer), std::end(buffer), 0xEE);
  uint32_t bytes_read = 0;
  ASSERT_EQ(blisp_device_flash_read(&device, 0x40, buffer, sizeof(buffer),
                                    &bytes_read),
            BLISP_OK);
  EXPECT_EQ(bytes_read, 10u);
  EXPECT_EQ(Bytes(buffer, buffer + 10), flash_contents(0x40, 10));
  EXPECT_EQ(buffer[10], 0xEE);
}

TEST_F(FlashRead, RejectsOverlongResponseWithoutTouchingBuffer) {
  port.queue(ok_response(Bytes(5, 0xA5)));
  uint8_t buffer[8];
  std::fill(std::begin(buffer), std::end(buffer), 0xEE);
  uint32_t bytes_read = 123;
  EXPECT_EQ(blisp_device_flash_read(&device, 0, buffer, 4, &bytes_read),
            BLISP_ERR_INVALID_RESPONSE);
  EXPECT_EQ(bytes_read, 0u);
  EXPECT_EQ(Bytes(buffer, buffer + sizeof(buffer)), Bytes(8, 0xEE));
}

TEST_F(FlashRead, ReadsMultipleChunks) {
  constexpr uint32_t kAddress = 0x2F00;
  constexpr uint32_t kSize = 2 * kMaxRequest + 100;
  serve_flash(kMaxRequest);
  ASSERT_EQ(blisp_easy_flash_read(&device, output, kAddress, kSize, nullptr),
            BLISP_OK);
  ASSERT_EQ(reads.size(), 3u);
  expect_request(0, kAddress, kMaxRequest);
  expect_request(1, kAddress + kMaxRequest, kMaxRequest);
  expect_request(2, kAddress + 2 * kMaxRequest, 100);
  EXPECT_EQ(output_contents(), flash_contents(kAddress, kSize));
}

TEST_F(FlashRead, ContinuesAfterClampedReads) {
  constexpr uint32_t kAddress = 0x10000;
  constexpr uint32_t kSize = 5000;
  constexpr uint32_t kChipLimit = 2000;
  serve_flash(kChipLimit);
  ASSERT_EQ(blisp_easy_flash_read(&device, output, kAddress, kSize, nullptr),
            BLISP_OK);
  ASSERT_EQ(reads.size(), 3u);
  expect_request(0, kAddress, kMaxRequest);
  expect_request(1, kAddress + kChipLimit, kSize - kChipLimit);
  expect_request(2, kAddress + 2 * kChipLimit, kSize - 2 * kChipLimit);
  EXPECT_EQ(output_contents(), flash_contents(kAddress, kSize));
}

TEST_F(FlashRead, ReportsProgress) {
  constexpr uint32_t kSize = kMaxRequest + 1;
  serve_flash(kMaxRequest);
  ASSERT_EQ(blisp_easy_flash_read(&device, output, 0, kSize, record_progress),
            BLISP_OK);
  const std::vector<std::pair<uint32_t, uint32_t>> expected = {
      {0, kSize}, {kMaxRequest, kSize}, {kSize, kSize}};
  EXPECT_EQ(progress, expected);
}

TEST_F(FlashRead, FailsOnZeroLengthResponse) {
  serve_flash(0);
  EXPECT_EQ(blisp_easy_flash_read(&device, output, 0, 16, record_progress),
            BLISP_ERR_INVALID_RESPONSE);
  EXPECT_EQ(reads.size(), kMaxAttempts);
  EXPECT_EQ(progress.size(), 1u);
}

TEST_F(FlashRead, FailsOnOverlongResponse) {
  serve_reads([](uint32_t, uint32_t size) {
    return ok_response(Bytes(size + 1, 0xA5));
  });
  EXPECT_EQ(blisp_easy_flash_read(&device, output, 0, 16, nullptr),
            BLISP_ERR_INVALID_RESPONSE);
  EXPECT_TRUE(output_contents().empty());
}

TEST_F(FlashRead, GivesUpOnRepeatedChipErrorAndKeepsVerifiedBlocks) {
  serve_reads([](uint32_t address, uint32_t size) {
    return address < kBlockSize ? ok_response(flash_contents(address, size))
                                : fail_response(0x0103);
  });
  EXPECT_EQ(blisp_easy_flash_read(&device, output, 0, 2 * kBlockSize, nullptr),
            BLISP_ERR_CHIP_ERR);
  EXPECT_EQ(device.error_code, 0x0103);
  EXPECT_EQ(reads.size(), kBlockSize / kMaxRequest + kMaxAttempts);
  EXPECT_EQ(output_contents(), flash_contents(0, kBlockSize));
}

TEST_F(FlashRead, FailsOnTruncatedResponse) {
  serve_reads([](uint32_t address, uint32_t size) {
    Bytes response = ok_response(flash_contents(address, size));
    response.pop_back();
    return response;
  });
  EXPECT_EQ(blisp_easy_flash_read(&device, output, 0, 16, nullptr),
            BLISP_ERR_INVALID_RESPONSE);
  EXPECT_TRUE(output_contents().empty());
}

TEST_F(FlashRead, VerifiesEachBlockOnce) {
  constexpr uint32_t kSize = kBlockSize + 100;
  serve_flash(kMaxRequest);
  ASSERT_EQ(blisp_easy_flash_read(&device, output, 0x100, kSize, nullptr),
            BLISP_OK);
  std::vector<std::pair<uint32_t, uint32_t>> hashed;
  for (const SentCommand& command : port.commands) {
    if (command.id == BLISP_CMD_FLASH_XIP_READSHA) {
      hashed.emplace_back(read_u32(command.payload, 0),
                          read_u32(command.payload, 4));
    }
  }
  const std::vector<std::pair<uint32_t, uint32_t>> expected = {
      {0x100, kBlockSize}, {0x100 + kBlockSize, 100}};
  EXPECT_EQ(hashed, expected);
  EXPECT_EQ(output_contents(), flash_contents(0x100, kSize));
}

TEST_F(FlashRead, RepeatsACutOffReplyInSmallerPieces) {
  constexpr uint32_t kBadAddress = 2 * kMaxRequest;
  constexpr uint32_t kGoodSize = 1024;
  serve_reads([](uint32_t address, uint32_t size) {
    Bytes response = ok_response(flash_contents(address, size));
    if (address == kBadAddress && size > kGoodSize) {
      response.resize(response.size() - 512);
    }
    return response;
  });
  ASSERT_EQ(blisp_easy_flash_read(&device, output, 0, kBlockSize, nullptr),
            BLISP_OK);
  EXPECT_EQ(output_contents(), flash_contents(0, kBlockSize));
  // Earlier data is kept, and later requests have the full size again.
  expect_request(2, kBadAddress, kMaxRequest);
  expect_request(3, kBadAddress, kMaxRequest / 2);
  expect_request(4, kBadAddress, kGoodSize);
  expect_request(5, kBadAddress + kGoodSize, kMaxRequest);
}

TEST_F(FlashRead, DoesNotSplitRequestsBelowAPage) {
  EXPECT_EQ(blisp_easy_flash_read(&device, output, 0, 16, nullptr),
            BLISP_ERR_NO_RESPONSE);
  serve_reads([](uint32_t, uint32_t) { return fail_response(0x0103); });
  EXPECT_EQ(blisp_easy_flash_read(&device, output, 0, 1024, nullptr),
            BLISP_ERR_CHIP_ERR);
  ASSERT_EQ(reads.size(), kMaxAttempts);
  expect_request(3, 0, 256);
  expect_request(4, 0, 256);
}

class FlashReadFault
    : public FlashRead,
      public ::testing::WithParamInterface<void (*)(Bytes& response)> {};

TEST_P(FlashReadFault, IsRepairedByReadingAgain) {
  constexpr uint32_t kSize = kBlockSize + 3 * kMaxRequest;
  serve_reads([this](uint32_t address, uint32_t size) {
    Bytes response = ok_response(flash_contents(address, size));
    if (reads.size() == 2) {
      GetParam()(response);
    }
    return response;
  });
  ASSERT_EQ(blisp_easy_flash_read(&device, output, 0, kSize, nullptr),
            BLISP_OK);
  EXPECT_GT(reads.size(), kSize / kMaxRequest);
  EXPECT_EQ(output_contents(), flash_contents(0, kSize));
}

INSTANTIATE_TEST_SUITE_P(
    Faults,
    FlashReadFault,
    ::testing::Values(
        // Stray byte before the status
        [](Bytes& response) { response.insert(response.begin(), 0xFF); },
        // An inserted byte pushes the last payload byte into the next read.
        [](Bytes& response) { response.insert(response.begin() + 100, 0xFF); },
        [](Bytes& response) { response.erase(response.begin() + 100); },
        [](Bytes& response) { response[100] ^= 0x01; },
        [](Bytes& response) { response.clear(); }));

TEST_F(FlashRead, FailsWhenDataNeverMatchesHash) {
  serve_reads([](uint32_t address, uint32_t size) {
    Bytes contents = flash_contents(address, size);
    contents[0] ^= 0x01;
    return ok_response(contents);
  });
  EXPECT_EQ(blisp_easy_flash_read(&device, output, 0, 16, nullptr),
            BLISP_ERR_VERIFY_FAILED);
  EXPECT_EQ(reads.size(), kMaxAttempts);
  EXPECT_TRUE(output_contents().empty());
}

TEST_F(FlashRead, DoesNotHashOnChipsWithoutSupport) {
  device = open_fake_device(port, blisp_chip_bl70x);
  serve_flash(kMaxRequest);
  ASSERT_EQ(blisp_easy_flash_read(&device, output, 0, 16, nullptr), BLISP_OK);
  EXPECT_EQ(port.commands.size(), 1u);
}

TEST_F(FlashRead, GivesUpOnChipThatKeepsSending) {
  // Simulate continuous application logs during recovery.
  port.queue(Bytes(1000000, 'x'));
  EXPECT_EQ(blisp_easy_flash_read(&device, output, 0, 16, nullptr),
            BLISP_ERR_NO_RESPONSE);
}

TEST_F(FlashRead, FailsWithoutResponse) {
  EXPECT_EQ(blisp_easy_flash_read(&device, output, 0, 16, nullptr),
            BLISP_ERR_NO_RESPONSE);
}

TEST_F(FlashRead, FailsWhenOutputCannotBeWritten) {
  const std::string path = ::testing::TempDir() + "blisp_flash_read_only";
  FILE* created = std::fopen(path.c_str(), "wb");
  ASSERT_NE(created, nullptr);
  std::fclose(created);
  FILE* read_only = std::fopen(path.c_str(), "rb");
  ASSERT_NE(read_only, nullptr);

  serve_flash(kMaxRequest);
  EXPECT_EQ(blisp_easy_flash_read(&device, read_only, 0, 16, nullptr),
            static_cast<int32_t>(BLISP_EASY_ERR_TRANSPORT_ERROR));

  std::fclose(read_only);
  std::remove(path.c_str());
}

TEST_F(FlashRead, RejectsAddressOverflow) {
  serve_flash(kMaxRequest);
  EXPECT_EQ(blisp_easy_flash_read(&device, output, 0xFFFFFFFC, 5, nullptr),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_easy_flash_read(&device, output, 2, UINT32_MAX, nullptr),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(port.commands.empty());
}

TEST_F(FlashRead, ReadsUpToEndOfAddressSpace) {
  serve_flash(kMaxRequest);
  EXPECT_EQ(blisp_easy_flash_read(&device, output, 0xFFFFFFFC, 4, nullptr),
            BLISP_OK);
  expect_request(0, 0xFFFFFFFC, 4);
  EXPECT_EQ(output_contents(), flash_contents(0xFFFFFFFC, 4));
}

TEST_F(FlashRead, RejectsReadAcrossFlashEndBeforeAnyTransfer) {
  device.flash_limit_bytes = kBlockSize;
  EXPECT_EQ(blisp_easy_flash_read(&device, output, 0, kBlockSize + 1, nullptr),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(output_contents().empty());
  EXPECT_TRUE(port.commands.empty());
}

struct ReceivedBlocks {
  std::vector<uint32_t> sizes;
  Bytes contents;
  size_t max_count = SIZE_MAX;
};

static bool receive_block(void* user_data, const uint8_t* data, uint32_t size) {
  ReceivedBlocks& blocks = *static_cast<ReceivedBlocks*>(user_data);
  blocks.sizes.push_back(size);
  blocks.contents.insert(blocks.contents.end(), data, data + size);
  return blocks.sizes.size() < blocks.max_count;
}

TEST_F(FlashRead, CallbackGetsBlocksInAddressOrder) {
  constexpr uint32_t kAddress = 0x100;
  constexpr uint32_t kSize = 2 * kBlockSize + 5;
  serve_flash(kMaxRequest);
  ReceivedBlocks blocks;
  ASSERT_EQ(blisp_easy_flash_read_callback(&device, kAddress, kSize,
                                           receive_block, &blocks, nullptr),
            BLISP_OK);
  EXPECT_EQ(blocks.sizes, (std::vector<uint32_t>{kBlockSize, kBlockSize, 5}));
  EXPECT_EQ(blocks.contents, flash_contents(kAddress, kSize));
}

TEST_F(FlashRead, CallbackNeverGetsUnverifiedData) {
  serve_reads([this](uint32_t address, uint32_t size) {
    Bytes contents = flash_contents(address, size);
    if (reads.size() == 1) {
      contents[0] ^= 0x01;
    }
    return ok_response(contents);
  });
  ReceivedBlocks blocks;
  ASSERT_EQ(blisp_easy_flash_read_callback(&device, 0, 16, receive_block,
                                           &blocks, nullptr),
            BLISP_OK);
  EXPECT_EQ(reads.size(), 2u);
  EXPECT_EQ(blocks.sizes, std::vector<uint32_t>{16});
  EXPECT_EQ(blocks.contents, flash_contents(0, 16));
}

TEST_F(FlashRead, CallbackCanStopTheRead) {
  serve_flash(kMaxRequest);
  ReceivedBlocks blocks;
  blocks.max_count = 1;
  EXPECT_EQ(
      blisp_easy_flash_read_callback(&device, 0, 3 * kBlockSize, receive_block,
                                     &blocks, nullptr),
      static_cast<int32_t>(BLISP_EASY_ERR_TRANSPORT_ERROR));
  EXPECT_EQ(blocks.sizes.size(), 1u);
  EXPECT_EQ(reads.size(), kBlockSize / kMaxRequest);
}

TEST_F(FlashRead, RejectsMissingCallbackAndOutput) {
  EXPECT_EQ(blisp_easy_flash_read_callback(&device, 0, 16, nullptr, nullptr,
                                           nullptr),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_easy_flash_read(&device, nullptr, 0, 16, nullptr),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(port.commands.empty());
}

TEST_F(FlashRead, StopsWhenTheChipTricklesData) {
  constexpr uint64_t kReplyMs = 900;
  uint64_t start_ms = fake_time_ms;
  serve_reads([](uint32_t address, uint32_t) {
    fake_time_ms += kReplyMs;
    return ok_response(flash_contents(address, 1));
  });
  EXPECT_EQ(
      blisp_easy_flash_read(&device, output, 0, kBlockSize, nullptr),
      BLISP_ERR_TIMEOUT);
  // One byte per reply would take 16 hours. A retry would double the time.
  EXPECT_LT(fake_time_ms - start_ms, 60u * 1000);
  EXPECT_TRUE(output_contents().empty());
}
