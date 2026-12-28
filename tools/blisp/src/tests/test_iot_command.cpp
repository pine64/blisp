// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <string>
#include <vector>
#include "fake_chip.h"
#include "firmware_files.h"

extern "C" {
#include "../cmd.h"
}

class IotCommand : public ::testing::Test {
 protected:
  void SetUp() override {
    fake_list_usb_bootloader();
    chip.state = FakeChip::State::kLoader;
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

  FakeSerialPort& port = fake_named_port("usb-isp");
  FakeChip chip{port, BLISP_CHIP_BL70X};
};

TEST_F(IotCommand, ErasesWithoutFile) {
  ASSERT_EQ(run({"IoT", "-c", "bl70x", "--chiperase"}), BLISP_OK);
  ASSERT_EQ(chip.operation_commands().size(), 1u);
  EXPECT_EQ(chip.operation_commands().front().id, kChipErase);
  EXPECT_EQ(port.open_count, 0);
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
  EXPECT_EQ(port.times_opened, 0);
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
  EXPECT_EQ(port.times_opened, 0);
}

TEST_F(IotCommand, RejectsEmptyOrMissingFileBeforeOpeningDevice) {
  TemporaryFile file(".bin", "");
  for (const auto& path : {file.path(), file.path() + ".missing"}) {
    EXPECT_EQ(run({"iot", "-c", "bl70x", "-s", path, "-l", "0"}),
              BLISP_ERR_CANT_OPEN_FILE);
  }
  EXPECT_EQ(port.times_opened, 0);
}

TEST_F(IotCommand, ProgramsRawBytesAtRequestedOffset) {
  TemporaryFile file(".bin", binary({0, 0xFF, 0x5A}));
  ASSERT_EQ(run({"iot", "-c", "bl70x", "-s", file.path(), "-l", "4096"}),
            BLISP_OK);
  const auto commands = chip.operation_commands();
  ASSERT_GE(commands.size(), 2u);
  EXPECT_EQ(commands[1].id, kFlashWrite);
  EXPECT_EQ(commands[1].payload, (Bytes{0, 0x10, 0, 0, 0, 0xFF, 0x5A}));
}

TEST_F(IotCommand, PrintsBl808BlockProgressOnce) {
  chip.type = BLISP_CHIP_BL808;
  chip.state = FakeChip::State::kRom;
  chip.jedec_reply = {0xef, 0x60, 0x14, 0x80};
  TemporaryFile file(".bin", std::string(0x10000 + 0x4000, 'x'));
  ::testing::internal::CaptureStdout();
  blisp_return_t ret =
      run({"iot", "-c", "bl808", "-s", file.path(), "-l", "0", "--reset"});
  std::string output = ::testing::internal::GetCapturedStdout();
  ASSERT_EQ(ret, BLISP_OK);
  const std::string expected =
      "Writing the data...\n"
      "0b / 81920 (0.00%)\n"
      "65536b / 81920 (80.00%)\n"
      "81920b / 81920 (100.00%)\n"
      "Verify OK!\n"
      "Resetting the chip.\n"
      "Download complete!\n";
  ASSERT_GE(output.size(), expected.size());
  EXPECT_EQ(output.substr(output.size() - expected.size()), expected);
}

TEST_F(IotCommand, NamesTheFileThatCouldNotBeWritten) {
  chip.on_command = [](const SentCommand& command, Bytes& reply) {
    if (command.id == kFlashErase) {
      reply = fail_response(0x0103);
    }
  };
  TemporaryFile file(".bin", "abc");
  ::testing::internal::CaptureStderr();
  EXPECT_EQ(run({"iot", "-c", "bl70x", "-s", file.path(), "-l", "4096"}),
            BLISP_ERR_CHIP_ERR);
  std::string error = ::testing::internal::GetCapturedStderr();
  EXPECT_NE(error.find("Failed to write 3 bytes of \"" + file.path() +
                       "\" to flash at 0x00001000, ret: -7\n"),
            std::string::npos)
      << error;
}
