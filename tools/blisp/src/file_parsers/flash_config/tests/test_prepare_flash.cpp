// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <cstdio>
#include <fstream>
#include <string>
#include "fake_serial_port.h"

extern "C" {
#include "common.h"
}

static const char kTestConf[] =
    SOURCE_DIR "/tools/blisp/src/file_parsers/flash_config/tests/test.conf";

static constexpr uint8_t kGetBootInfo = 0x10;
static constexpr size_t kInterfaceSize = 4;
static constexpr size_t kConfigSize = 84;
// test.conf sets clkInvert to 0x3f; the built-in ef7015 entry uses 0x3d.
static constexpr size_t kClkInvertOffset = kInterfaceSize + 3;

// Version, flags, ef_sw_usage_0 with flash pin setting 0x04, and chip ID
static const Bytes kBootInfo = {1, 0, 0, 0, 0, 0, 0, 0, 0x00, 0x00, 0x01, 0x00,
                                1, 2, 3, 4, 5, 6, 0, 0, 0,    0,    0,    0};

class PrepareFlash : public ::testing::Test {
 protected:
  FakeSerialPort port;
  struct blisp_device device = open_fake_device(port, blisp_chip_bl808);
  Bytes jedec_id = {0xef, 0x60, 0x18, 0x00};

  void SetUp() override {
    port.on_command = [this](const SentCommand& command) -> Bytes {
      switch (command.id) {
        case kGetBootInfo:
          return ok_response(kBootInfo);
        case BLISP_CMD_FLASH_READ_JEDECID:
          return ok_response(jedec_id);
        default:
          return ok_response();
      }
    };
  }

  Bytes command_ids() const {
    Bytes ids;
    for (const SentCommand& command : port.commands) {
      ids.push_back(command.id);
    }
    return ids;
  }
};

static const Bytes kFullSequence = {
    kGetBootInfo, BLISP_CMD_CLK_SET, BLISP_CMD_FLASH_SET_PARA,
    BLISP_CMD_FLASH_READ_JEDECID, BLISP_CMD_FLASH_SET_PARA};

TEST_F(PrepareFlash, DetectsFlashAndPrintsIt) {
  ::testing::internal::CaptureStdout();
  blisp_return_t ret = blisp_common_prepare_flash(&device, nullptr, false);
  std::string output = ::testing::internal::GetCapturedStdout();
  ASSERT_EQ(ret, BLISP_OK);
  EXPECT_EQ(command_ids(), kFullSequence);
  EXPECT_EQ(port.commands.back().payload.size(), kInterfaceSize + kConfigSize);
  EXPECT_NE(output.find("0x04, JEDEC ID: ef6018, capacity: 16384 KiB"),
            std::string::npos)
      << output;
}

TEST_F(PrepareFlash, UsesConfigFileInsteadOfBuiltInConfig) {
  jedec_id = {0xef, 0x70, 0x15, 0x00};
  ASSERT_EQ(blisp_common_prepare_flash(&device, nullptr, false), BLISP_OK);
  EXPECT_EQ(port.commands.back().payload.at(kClkInvertOffset), 0x3d);

  port.commands.clear();
  ASSERT_EQ(blisp_common_prepare_flash(&device, kTestConf, false), BLISP_OK);
  EXPECT_EQ(command_ids(), kFullSequence);
  EXPECT_EQ(port.commands.back().payload.at(kClkInvertOffset), 0x3f);
}

TEST_F(PrepareFlash, SendsNothingWhenConfigFileIsMissing) {
  EXPECT_EQ(blisp_common_prepare_flash(&device, SOURCE_DIR "/missing.conf",
                                       false),
            BLISP_ERR_CANT_OPEN_FILE);
  EXPECT_TRUE(port.commands.empty());
}

TEST_F(PrepareFlash, SendsNothingWhenConfigFileIsInvalid) {
  const std::string path = ::testing::TempDir() + "blisp_prepare_invalid.conf";
  std::ofstream(path) << "[FLASH_CFG]\nmfg_id=0xef\n";
  EXPECT_EQ(blisp_common_prepare_flash(&device, path.c_str(), false),
            BLISP_ERR_UNKNOWN);
  EXPECT_TRUE(port.commands.empty());
  std::remove(path.c_str());
}

TEST_F(PrepareFlash, RejectsConfigFileForOtherChips) {
  device = open_fake_device(port, blisp_chip_bl70x);
  ::testing::internal::CaptureStderr();
  blisp_return_t ret = blisp_common_prepare_flash(&device, kTestConf, false);
  std::string error = ::testing::internal::GetCapturedStderr();
  EXPECT_EQ(ret, BLISP_ERR_INVALID_CHIP_TYPE);
  EXPECT_TRUE(port.commands.empty());
  EXPECT_NE(error.find("bl70x"), std::string::npos) << error;
  EXPECT_NE(error.find(kTestConf), std::string::npos) << error;
}

TEST_F(PrepareFlash, FailsWithoutFlash) {
  jedec_id = {0xff, 0xff, 0xff, 0x00};
  EXPECT_EQ(blisp_common_prepare_flash(&device, nullptr, false),
            BLISP_ERR_DEVICE_NOT_FOUND);
  EXPECT_EQ(port.commands.back().id, BLISP_CMD_FLASH_READ_JEDECID);
}

TEST_F(PrepareFlash, DefaultConfigRequiresExplicitOptIn) {
  jedec_id = {0x12, 0x34, 0x17, 0};
  EXPECT_EQ(blisp_common_prepare_flash(&device, nullptr, false),
            BLISP_ERR_FLASH_CONFIG);
  EXPECT_EQ(port.commands.back().id, BLISP_CMD_FLASH_READ_JEDECID);
  EXPECT_EQ(blisp_common_prepare_flash(&device, nullptr, true), BLISP_OK);
  EXPECT_EQ(port.commands.back().payload.size(), kInterfaceSize + kConfigSize);
}

TEST_F(PrepareFlash, RejectsConflictingConfigOptions) {
  EXPECT_EQ(blisp_common_prepare_flash(&device, kTestConf, true),
            BLISP_ERR_FLASH_CONFIG);
  EXPECT_TRUE(port.commands.empty());
}

TEST_F(PrepareFlash, ReconnectedLoaderDetectsCapacityBeforeProgramming) {
  device = open_fake_device(port, blisp_chip_bl70x);
  port.on_command = [](const SentCommand& command) {
    if (command.id == BLISP_CMD_GET_BOOTINFO) {
      return ok_response(Bytes(24, 0xff));
    }
    return ok_response({0xc2, 0x20, 0x14, 0x80});
  };
  ASSERT_EQ(blisp_common_prepare_flash(&device, nullptr, false), BLISP_OK);
  EXPECT_EQ(command_ids(), Bytes({kGetBootInfo, BLISP_CMD_FLASH_READ_JEDECID}));
  EXPECT_EQ(device.flash_limit_bytes, 1024u * 1024u);
}
