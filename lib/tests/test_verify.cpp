// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <algorithm>
#include "fake_serial_port.h"

static constexpr uint32_t kAddress = 0x00012345;
static constexpr uint16_t kChipError = 0x0103;
// The XIP start ACK precedes the hash response.
static constexpr size_t kShaReadIndex = 1;

static const Bytes kData = {'a', 'b', 'c'};
// SHA-256 of "abc", from the examples NIST publishes for FIPS 180-4
static const Bytes kDataDigest = {
    0xba, 0x78, 0x16, 0xbf, 0x8f, 0x01, 0xcf, 0xea, 0x41, 0x41, 0x40,
    0xde, 0x5d, 0xae, 0x22, 0x23, 0xb0, 0x03, 0x61, 0xa3, 0x96, 0x17,
    0x7a, 0x9c, 0xb4, 0x10, 0xff, 0x61, 0xf2, 0x00, 0x15, 0xad};

static const Bytes kFullSequence = {BLISP_CMD_XIP_READ_START,
                                    BLISP_CMD_FLASH_XIP_READSHA,
                                    BLISP_CMD_XIP_READ_FINISH};

class BlispVerify : public ::testing::Test {
 protected:
  FakeSerialPort port;
  struct blisp_device device = open_fake_device(port, blisp_chip_bl808);
  Bytes start_response = ok_response();
  Bytes sha_response = ok_response(kDataDigest);
  Bytes finish_response = ok_response();
  uint8_t digest[BLISP_SHA256_SIZE] = {};

  void SetUp() override {
    port.on_command = [this](const SentCommand& command) -> Bytes {
      switch (command.id) {
        case BLISP_CMD_XIP_READ_START:
          return start_response;
        case BLISP_CMD_FLASH_XIP_READSHA:
          return sha_response;
        case BLISP_CMD_XIP_READ_FINISH:
          return finish_response;
        default:
          ADD_FAILURE() << "Unexpected command " << int{command.id};
          return {};
      }
    };
  }

  Bytes sent_ids() const {
    Bytes ids;
    for (const SentCommand& command : port.commands) {
      ids.push_back(command.id);
    }
    return ids;
  }

  blisp_return_t read_sha256(uint32_t length) {
    return blisp_device_flash_xip_sha256(&device, kAddress, length, digest);
  }

  blisp_return_t verify() {
    return blisp_easy_flash_verify(&device, kData.data(), kAddress,
                                   static_cast<uint32_t>(kData.size()));
  }

  unsigned int sha_timeout_ms(uint32_t length) {
    port.read_timeouts_ms.clear();
    EXPECT_EQ(blisp_device_flash_xip_sha256(&device, 0, length, digest),
              BLISP_OK);
    return port.read_timeouts_ms.at(kShaReadIndex);
  }
};

TEST_F(BlispVerify, SendsXipSequenceAndReturnsDigest) {
  ASSERT_EQ(read_sha256(0x00ABCDEF), BLISP_OK);
  EXPECT_EQ(Bytes(digest, digest + sizeof(digest)), kDataDigest);

  ASSERT_EQ(sent_ids(), kFullSequence);
  EXPECT_TRUE(port.commands[0].payload.empty());
  EXPECT_EQ(port.commands[1].payload,
            Bytes({0x45, 0x23, 0x01, 0x00, 0xEF, 0xCD, 0xAB, 0x00}));
  // Low byte of the sum of the payload and its length, 0x2D8
  EXPECT_EQ(port.commands[1].checksum, 0xD8);
  EXPECT_TRUE(port.commands[2].payload.empty());
  EXPECT_TRUE(port.rx.empty());
}

TEST_F(BlispVerify, StartFailureSendsNothingElse) {
  start_response = fail_response(kChipError);
  EXPECT_EQ(read_sha256(1), BLISP_ERR_CHIP_ERR);
  EXPECT_EQ(device.error_code, kChipError);
  EXPECT_EQ(sent_ids(), Bytes({BLISP_CMD_XIP_READ_START}));
}

TEST_F(BlispVerify, LeavesXipModeWhenStartResponseIsLost) {
  start_response = {};
  EXPECT_EQ(read_sha256(1), BLISP_ERR_NO_RESPONSE);
  EXPECT_EQ(sent_ids(),
            Bytes({BLISP_CMD_XIP_READ_START, BLISP_CMD_XIP_READ_FINISH}));
}

TEST_F(BlispVerify, LeavesXipModeAfterChipError) {
  sha_response = fail_response(kChipError);
  EXPECT_EQ(read_sha256(1), BLISP_ERR_CHIP_ERR);
  EXPECT_EQ(sent_ids(), kFullSequence);
}

TEST_F(BlispVerify, LeavesXipModeAfterMissingResponse) {
  sha_response = {};
  EXPECT_EQ(read_sha256(1), BLISP_ERR_NO_RESPONSE);
  EXPECT_EQ(sent_ids(), kFullSequence);
}

TEST_F(BlispVerify, ReturnsFirstErrorWhenFinishFailsToo) {
  sha_response = {};
  finish_response = fail_response(kChipError);
  EXPECT_EQ(read_sha256(1), BLISP_ERR_NO_RESPONSE);
  EXPECT_EQ(sent_ids(), kFullSequence);
}

TEST_F(BlispVerify, ReportsFinishFailure) {
  finish_response = fail_response(kChipError);
  EXPECT_EQ(read_sha256(1), BLISP_ERR_CHIP_ERR);
  EXPECT_EQ(verify(), BLISP_ERR_CHIP_ERR);
}

TEST_F(BlispVerify, RejectsWrongDigestLength) {
  for (size_t size : {0, 31, 33}) {
    SCOPED_TRACE(size);
    port.commands.clear();
    sha_response = ok_response(Bytes(size, 0xA5));
    EXPECT_EQ(read_sha256(1), BLISP_ERR_INVALID_RESPONSE);
    EXPECT_EQ(sent_ids(), kFullSequence);
    EXPECT_TRUE(port.rx.empty());
  }
}

TEST_F(BlispVerify, RejectsTruncatedDigest) {
  sha_response.pop_back();
  EXPECT_EQ(read_sha256(1), BLISP_ERR_INVALID_RESPONSE);
  EXPECT_EQ(sent_ids(), kFullSequence);
}

TEST_F(BlispVerify, RejectsZeroLength) {
  EXPECT_EQ(read_sha256(0), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_easy_flash_verify(&device, kData.data(), kAddress, 0),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(port.commands.empty());
}

TEST_F(BlispVerify, TimeoutGrowsWithLength) {
  // BL616 timing reference: Flash Cube User Guide §5, 828960 bytes in 686 ms.
  constexpr uint32_t kLoggedSize = 828960;
  constexpr unsigned int kLoggedMs = 686;
  constexpr uint32_t k16MiB = 16 * 1024 * 1024;

  EXPECT_GE(sha_timeout_ms(1), 1000u);
  EXPECT_GT(sha_timeout_ms(kLoggedSize), 5 * kLoggedMs);
  EXPECT_GT(sha_timeout_ms(k16MiB), 5 * (k16MiB / kLoggedSize) * kLoggedMs);
}

TEST_F(BlispVerify, TimeoutDoesNotOverflow) {
  unsigned int previous_ms = 0;
  for (uint32_t length :
       {uint32_t{1}, uint32_t{1} << 24, uint32_t{1} << 28, UINT32_MAX}) {
    SCOPED_TRACE(length);
    unsigned int timeout_ms = sha_timeout_ms(length);
    EXPECT_GT(timeout_ms, previous_ms);
    previous_ms = timeout_ms;
  }
}

TEST_F(BlispVerify, NoReadWaitsForever) {
  ASSERT_EQ(verify(), BLISP_OK);
  ASSERT_FALSE(port.read_timeouts_ms.empty());
  // libserialport treats a timeout of 0 as no timeout
  EXPECT_EQ(std::count(port.read_timeouts_ms.begin(),
                       port.read_timeouts_ms.end(), 0u),
            0);
}

TEST_F(BlispVerify, AcceptsMatchingFlash) {
  EXPECT_EQ(verify(), BLISP_OK);
  ASSERT_EQ(sent_ids(), kFullSequence);
  EXPECT_EQ(read_u32(port.commands[1].payload, 0), kAddress);
  EXPECT_EQ(read_u32(port.commands[1].payload, 4), kData.size());
}

TEST_F(BlispVerify, ReportsMismatchWithBothDigests) {
  Bytes flash_digest = kDataDigest;
  flash_digest.back() ^= 1;
  sha_response = ok_response(flash_digest);

  ::testing::internal::CaptureStderr();
  blisp_return_t ret = verify();
  std::string output = ::testing::internal::GetCapturedStderr();

  EXPECT_EQ(ret, BLISP_ERR_VERIFY_FAILED);
  EXPECT_EQ(sent_ids(), kFullSequence);
  const std::string common =
      "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015";
  EXPECT_NE(output.find(common + "ad"), std::string::npos) << output;
  EXPECT_NE(output.find(common + "ac"), std::string::npos) << output;
}

TEST_F(BlispVerify, VerifyPassesOnChipErrors) {
  sha_response = fail_response(kChipError);
  EXPECT_EQ(verify(), BLISP_ERR_CHIP_ERR);
}

TEST_F(BlispVerify, UnsupportedChipSendsNothing) {
  for (struct blisp_chip* chip : {&blisp_chip_bl60x, &blisp_chip_bl70x}) {
    SCOPED_TRACE(chip->type_str);
    device = open_fake_device(port, *chip);
    EXPECT_EQ(verify(), BLISP_ERR_NOT_IMPLEMENTED);
    EXPECT_TRUE(port.commands.empty());
  }
}

TEST_F(BlispVerify, RejectsWrappingAndOutOfFlashHashes) {
  EXPECT_EQ(read_sha256(UINT32_MAX), BLISP_ERR_INVALID_COMMAND);
  device.flash_limit_bytes = kAddress + 8;
  EXPECT_EQ(read_sha256(9), BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(port.commands.empty());
  EXPECT_EQ(read_sha256(8), BLISP_OK);
}
