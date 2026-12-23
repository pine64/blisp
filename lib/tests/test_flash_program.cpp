// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <algorithm>
#include <string>
#include <utility>
#include "fake_serial_port.h"

extern "C" {
#include "blisp_sha256.h"
}

static constexpr uint8_t kCmdFlashWrite = 0x31;
static constexpr uint8_t kCmdFlashWriteCheck = 0x3A;
static constexpr uint32_t kSectorSize = 0x1000;
static constexpr uint32_t kBlockSize = 0x10000;
static constexpr uint32_t kFlashSize = 4 * kBlockSize;
static constexpr int kMaxAttempts = 5;
static constexpr uint8_t kOldContents = 0xC3;

using Ranges = std::vector<std::pair<uint32_t, uint32_t>>;

static Bytes test_data(size_t size) {
  Bytes data(size);
  for (size_t i = 0; i < size; i++) {
    data[i] = static_cast<uint8_t>(i ^ (i >> 8) * 7 ^ (i >> 16));
  }
  return data;
}

class FlashProgram : public ::testing::Test {
 protected:
  void SetUp() override {
    last_command_ms = fake_time_ms;
    port.on_handshake = [this] {
      if (!needs_handshake()) {
        ADD_FAILURE() << "Handshake while the BootROM expects a command";
      }
      last_command_ms = fake_time_ms;
      return ok_response();
    };
    port.on_command = [this](const SentCommand& command) {
      if (needs_handshake()) {
        return Bytes{};
      }
      last_command_ms = fake_time_ms;
      bool execute = true;
      Bytes response = ok_response();
      if (fault) {
        fault(command, execute, response);
      }
      if (execute) {
        Bytes result = run(command);
        // Keep injected errors and truncated replies.
        if (response == ok_response()) {
          response = result;
        }
      }
      return response;
    };
  }

  // Model the idle timeout observed on BL808 ROM 1.0.8.8.
  bool needs_handshake() const {
    return device.chip->type == BLISP_CHIP_BL808 &&
           fake_time_ms - last_command_ms >= 2000;
  }

  // NOR programming clears bits; erasing sets a whole sector to 0xFF.
  Bytes run(const SentCommand& command) {
    if (command.id == BLISP_CMD_FLASH_ERASE) {
      uint32_t start = read_u32(command.payload, 0);
      uint32_t end = read_u32(command.payload, 4);
      erased.emplace_back(start, end);
      std::fill(flash.begin() + start / kSectorSize * kSectorSize,
                flash.begin() + (end / kSectorSize + 1) * kSectorSize, 0xFF);
    } else if (command.id == kCmdFlashWrite) {
      uint32_t address = read_u32(command.payload, 0);
      for (size_t i = 4; i < command.payload.size(); i++) {
        flash.at(address + i - 4) &= command.payload[i];
      }
      if (stuck_address < flash.size()) {
        flash[stuck_address] = 0;
      }
    } else if (command.id == BLISP_CMD_GET_BOOTINFO) {
      return ok_response(Bytes(24, 0));
    } else if (command.id == BLISP_CMD_XIP_READ_START) {
      xip_mode = true;
    } else if (command.id == BLISP_CMD_XIP_READ_FINISH) {
      xip_mode = false;
    } else if (command.id == BLISP_CMD_FLASH_XIP_READSHA) {
      EXPECT_TRUE(xip_mode);
      Bytes digest(BLISP_SHA256_SIZE);
      blisp_sha256_calculate(&flash.at(read_u32(command.payload, 0)),
                             read_u32(command.payload, 4), digest.data());
      return ok_response(digest);
    }
    return ok_response();
  }

  blisp_return_t program(const Bytes& data, uint32_t address) {
    return blisp_easy_flash_program(&device, data.data(), address,
                                    static_cast<uint32_t>(data.size()),
                                    nullptr);
  }

  int count(uint8_t id) const {
    return static_cast<int>(
        std::count_if(port.commands.begin(), port.commands.end(),
                      [id](const SentCommand& c) { return c.id == id; }));
  }

  // Bytes outside the erased sectors must remain intact.
  void expect_programmed(const Bytes& data, uint32_t address) {
    Bytes expected(kFlashSize, kOldContents);
    size_t end = address + data.size();
    std::fill(expected.begin() + address / kSectorSize * kSectorSize,
              expected.begin() + ((end - 1) / kSectorSize + 1) * kSectorSize,
              0xFF);
    std::copy(data.begin(), data.end(), expected.begin() + address);
    EXPECT_TRUE(flash == expected);
  }

  // Inject a fault on the given occurrence of this command (one-based).
  void fail_once(uint8_t id,
                 int index,
                 std::function<void(bool& execute, Bytes& response)> effect) {
    fault = [this, id, index, effect](const SentCommand& command, bool& execute,
                                      Bytes& response) {
      if (command.id == id && count(id) == index) {
        effect(execute, response);
      }
    };
  }

  FakeSerialPort port;
  struct blisp_device device = open_fake_device(port, blisp_chip_bl808);
  Bytes flash = Bytes(kFlashSize, kOldContents);
  Ranges erased;
  uint64_t last_command_ms = 0;
  bool xip_mode = false;
  // Force this byte to zero after programming. SIZE_MAX disables the fault.
  size_t stuck_address = SIZE_MAX;
  std::function<void(const SentCommand&, bool&, Bytes&)> fault;
};

TEST_F(FlashProgram, ErasesAndWritesInBlocks) {
  Bytes data = test_data(kBlockSize + 5000);
  ASSERT_EQ(program(data, kBlockSize), BLISP_OK);
  expect_programmed(data, kBlockSize);
  EXPECT_EQ(erased, (Ranges{{kBlockSize, 2 * kBlockSize - 1},
                            {2 * kBlockSize, 2 * kBlockSize + 4999}}));
}

TEST_F(FlashProgram, AlignsBlocksForUnalignedAddress) {
  constexpr uint32_t kAddress = kBlockSize - 0x1800;
  Bytes data = test_data(kBlockSize);
  ASSERT_EQ(program(data, kAddress), BLISP_OK);
  expect_programmed(data, kAddress);
  EXPECT_EQ(erased, (Ranges{{kAddress, kBlockSize - 1},
                            {kBlockSize, kAddress + kBlockSize - 1}}));
}

TEST_F(FlashProgram, DoesNotRewriteWhenOnlyTheLastResponseIsLost) {
  Bytes data = test_data(2000);
  fail_once(kCmdFlashWrite, 1,
            [](bool&, Bytes& response) { response.clear(); });
  ASSERT_EQ(program(data, 0), BLISP_OK);
  expect_programmed(data, 0);
  EXPECT_EQ(erased.size(), 1u);
  EXPECT_EQ(count(kCmdFlashWrite), 1);
}

TEST_F(FlashProgram, RewritesOnlySectorsThatDiffer) {
  Bytes data = test_data(kBlockSize);
  // Corrupt one sector before the first block hash.
  fail_once(BLISP_CMD_FLASH_XIP_READSHA, 1, [this](bool&, Bytes&) {
    flash[5 * kSectorSize + 7] ^= 0x10;
  });
  ASSERT_EQ(program(data, 0), BLISP_OK);
  expect_programmed(data, 0);
  EXPECT_EQ(erased, (Ranges{{0, kBlockSize - 1},
                            {5 * kSectorSize, 6 * kSectorSize - 1}}));
}

struct Fault {
  const char* name;
  uint8_t command;
  int index;
  void (*effect)(bool& execute, Bytes& response);
};

class FlashProgramFault : public FlashProgram,
                          public ::testing::WithParamInterface<Fault> {};

TEST_P(FlashProgramFault, IsRepaired) {
  constexpr uint32_t kAddress = 0x3000;
  Bytes data = test_data(kBlockSize + 3 * kSectorSize + 17);
  fail_once(GetParam().command, GetParam().index, GetParam().effect);
  ASSERT_EQ(program(data, kAddress), BLISP_OK);
  expect_programmed(data, kAddress);
}

INSTANTIATE_TEST_SUITE_P(
    Faults,
    FlashProgramFault,
    ::testing::Values(
        Fault{"EraseResponseLost", BLISP_CMD_FLASH_ERASE, 1,
              [](bool&, Bytes& response) { response.clear(); }},
        // Simulate a truncated erase ACK.
        Fault{"EraseResponseTruncated", BLISP_CMD_FLASH_ERASE, 2,
              [](bool&, Bytes& response) { response = {'K'}; }},
        Fault{"EraseNotDone", BLISP_CMD_FLASH_ERASE, 1,
              [](bool& execute, Bytes& response) {
                execute = false;
                response = fail_response(0x0103);
              }},
        Fault{"WriteResponseLost", kCmdFlashWrite, 3,
              [](bool&, Bytes& response) { response.clear(); }},
        Fault{"WriteNotDone", kCmdFlashWrite, 3,
              [](bool& execute, Bytes& response) {
                execute = false;
                response = fail_response(0x0103);
              }},
        Fault{"WriteSilentlyNotDone", kCmdFlashWrite, 3,
              [](bool& execute, Bytes&) { execute = false; }},
        Fault{"StrayByteBeforeStatus", kCmdFlashWrite, 3,
              [](bool&, Bytes& response) { response = {0xFF, 'O', 'K'}; }},
        Fault{"XipStartResponseLost", BLISP_CMD_XIP_READ_START, 1,
              [](bool&, Bytes& response) { response.clear(); }},
        Fault{"XipFinishResponseLost", BLISP_CMD_XIP_READ_FINISH, 1,
              [](bool&, Bytes& response) { response.clear(); }},
        Fault{"HashLost", BLISP_CMD_FLASH_XIP_READSHA, 1,
              [](bool&, Bytes& response) { response.clear(); }},
        Fault{"HashCorrupted", BLISP_CMD_FLASH_XIP_READSHA, 1,
              [](bool&, Bytes& response) {
                response = ok_response(Bytes(BLISP_SHA256_SIZE, 0));
              }}),
    [](const ::testing::TestParamInfo<Fault>& test) {
      return std::string(test.param.name);
    });

TEST_F(FlashProgram, GivesUpOnSectorThatNeverHoldsTheData) {
  stuck_address = kSectorSize + 1;
  EXPECT_EQ(program(test_data(2 * kBlockSize), 0), BLISP_ERR_VERIFY_FAILED);
  // Only the faulty sector should be erased again.
  ASSERT_EQ(erased.size(), static_cast<size_t>(kMaxAttempts));
  EXPECT_EQ(erased.back(), std::make_pair(kSectorSize, 2 * kSectorSize - 1));
  EXPECT_EQ(flash[kBlockSize], kOldContents);
}

TEST_F(FlashProgram, GivesUpWhenChipStopsAnswering) {
  port.on_command = nullptr;
  EXPECT_EQ(program(test_data(kBlockSize), 0), BLISP_ERR_NO_RESPONSE);
  EXPECT_EQ(count(BLISP_CMD_FLASH_ERASE), 1);
  EXPECT_EQ(count(kCmdFlashWrite), 0);
}

TEST_F(FlashProgram, FirstErrorIsFinalOnChipsWithoutHash) {
  device = open_fake_device(port, blisp_chip_bl70x);
  fail_once(kCmdFlashWrite, 1, [](bool& execute, Bytes& response) {
    execute = false;
    response = fail_response(0x0006);
  });
  EXPECT_EQ(program(test_data(5000), 0), BLISP_ERR_CHIP_ERR);
  EXPECT_EQ(port.commands.size(), 2u);
}

TEST_F(FlashProgram, ChecksForWriteErrorsOnChipsWithoutHash) {
  device = open_fake_device(port, blisp_chip_bl70x);
  Bytes data = test_data(kBlockSize + 5000);
  ASSERT_EQ(program(data, 0), BLISP_OK);
  expect_programmed(data, 0);
  EXPECT_EQ(erased, (Ranges{{0, kBlockSize + 4999}}));
  EXPECT_EQ(port.commands.back().id, kCmdFlashWriteCheck);
}

TEST_F(FlashProgram, RejectsImpossibleRanges) {
  uint8_t byte = 0;
  EXPECT_EQ(blisp_easy_flash_program(&device, &byte, 0, 0, nullptr),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_easy_flash_program(&device, &byte, 0xFFFFFFFF, 2, nullptr),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(port.commands.empty());
}

TEST_F(FlashProgram, NonstandardGeometryVerifiesWithoutSectorRepair) {
  device.sector_size_bytes = 8192;
  stuck_address = 1;
  EXPECT_EQ(program(test_data(kBlockSize + 1), 0), BLISP_ERR_VERIFY_FAILED);
  EXPECT_EQ(erased, (Ranges{{0, kBlockSize}}));
  EXPECT_EQ(count(BLISP_CMD_FLASH_XIP_READSHA), 1);
}

TEST_F(FlashProgram, NonstandardPageSizeStopsOnFirstError) {
  device.page_size_bytes = 512;
  fail_once(kCmdFlashWrite, 1,
            [](bool&, Bytes& response) { response.clear(); });
  EXPECT_EQ(program(test_data(kBlockSize), 0), BLISP_ERR_NO_RESPONSE);
  EXPECT_EQ(port.commands.size(), 2u);
}

TEST_F(FlashProgram, PartialSectorsEraseOnlyTheIntersectingSectors) {
  Bytes data = test_data(2);
  ASSERT_EQ(program(data, 2 * kSectorSize - 1), BLISP_OK);
  expect_programmed(data, 2 * kSectorSize - 1);
  EXPECT_EQ(erased, (Ranges{{2 * kSectorSize - 1, 2 * kSectorSize}}));
}

TEST_F(FlashProgram, RejectsOversizedImageBeforeFirstBlockErase) {
  device.flash_limit_bytes = kBlockSize;
  EXPECT_EQ(program(test_data(kBlockSize + 1), 0), BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(port.commands.empty());
}
