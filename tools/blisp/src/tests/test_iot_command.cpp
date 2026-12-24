// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <cstdlib>
#include <string>
#include <vector>
#include "fake_serial_port.h"
#include "firmware_files.h"
#include "parse_file.h"

extern "C" {
#include "../cmd.h"
#include "../common.h"
}

static FakeSerialPort* active_port;
static bool device_opened;

extern "C" {
blisp_return_t blisp_common_init_device(struct blisp_device* device,
                                        struct arg_str*,
                                        struct arg_str*,
                                        uint32_t) {
  device_opened = true;
  *device = open_fake_device(*active_port, blisp_chip_bl70x);
  return BLISP_OK;
}

blisp_return_t blisp_common_prepare_flash(struct blisp_device* device,
                                          const char*,
                                          bool) {
  device->sector_size_bytes = BLISP_SECTOR_SIZE_BYTES;
  return BLISP_OK;
}

void blisp_common_progress_callback(uint32_t, uint32_t) {}
}

class IotCommand : public ::testing::Test {
 protected:
  void SetUp() override {
    active_port = &port;
    device_opened = false;
    port.on_command = [](const SentCommand&) { return ok_response(); };
  }

  blisp_return_t run(std::vector<std::string> args) {
    args.insert(args.begin(), "blisp");
    std::vector<char*> argv;
    for (auto& arg : args) {
      argv.push_back(&arg[0]);
    }
    argv.push_back(nullptr);
    EXPECT_EQ(cmd_iot.args_init(), BLISP_OK);
    auto result =
        cmd_iot.args_parse_exec(static_cast<int>(args.size()), argv.data());
    cmd_iot.args_free();
    return result;
  }

  FakeSerialPort port;
};

TEST_F(IotCommand, ErasesWithoutFile) {
  ASSERT_EQ(run({"IoT", "-c", "bl70x", "--chiperase"}), BLISP_OK);
  ASSERT_EQ(port.commands.size(), 1u);
  EXPECT_EQ(port.commands.front().id, BLISP_CMD_FLASH_CHIPERASE);
}

TEST_F(IotCommand, RejectsConflictingEraseBeforeOpeningDevice) {
  TemporaryFile file(".bin", "data");
  EXPECT_EQ(run({"iot", "-c", "bl70x", "--chiperase", "-s", file.path()}),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(run({"iot", "-c", "bl70x", "--chiperase", "-l", "0"}),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(
      run({"iot", "-c", "bl70x", "--chiperase", "-s", file.path(), "-l", "0"}),
      BLISP_ERR_INVALID_COMMAND);
  EXPECT_FALSE(device_opened);
}

TEST_F(IotCommand, RejectsBadArgumentsBeforeOpeningDevice) {
  EXPECT_EQ(run({"iot", "--chiperase"}), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(run({"iota", "-c", "bl70x", "--chiperase"}),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(run({"iot", "-c", "bl70x", "--bogus"}), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(run({"iot", "-c", "bl70x", "-l", "0"}), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(run({"iot", "-c", "bl70x", "-s", "file"}),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(run({"iot", "-c", "bl70x", "-s", "file", "-l", "-1"}),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_FALSE(device_opened);
}

TEST_F(IotCommand, RejectsEmptyOrMissingFileBeforeOpeningDevice) {
  TemporaryFile file(".bin", "");
  for (const auto& path : {file.path(), file.path() + ".missing"}) {
    EXPECT_EQ(run({"iot", "-c", "bl70x", "-s", path, "-l", "0"}),
              BLISP_ERR_CANT_OPEN_FILE);
  }
  EXPECT_FALSE(device_opened);
}

TEST_F(IotCommand, ProgramsRawBytesAtRequestedOffset) {
  constexpr uint8_t kFlashWrite = 0x31;
  TemporaryFile file(".bin", binary({0, 0xFF, 0x5A}));
  ASSERT_EQ(run({"iot", "-c", "bl70x", "-s", file.path(), "-l", "4096"}),
            BLISP_OK);
  ASSERT_GE(port.commands.size(), 2u);
  EXPECT_EQ(port.commands[1].id, kFlashWrite);
  EXPECT_EQ(port.commands[1].payload, (Bytes{0, 0x10, 0, 0, 0, 0xFF, 0x5A}));
}

TEST(FileContents, EnforcesInclusiveLimitAndClearsOutputOnFailure) {
  TemporaryFile file(".bin", "abc");
  uint8_t sentinel = 0;
  uint8_t* data = &sentinel;
  EXPECT_EQ(get_file_contents_bounded(file.path().c_str(), &data, 2),
            PARSED_ERROR_TOO_BIG);
  EXPECT_EQ(data, nullptr);
  ASSERT_EQ(get_file_contents_bounded(file.path().c_str(), &data, 3), 3);
  ASSERT_NE(data, nullptr);
  EXPECT_EQ(data[2], 'c');
  std::free(data);
}
