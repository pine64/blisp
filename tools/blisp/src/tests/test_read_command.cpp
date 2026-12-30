// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>
#ifndef _WIN32
#include <sys/stat.h>
#endif

#include "fake_chip.h"

extern "C" {
#include "../cmd.h"
}

namespace fs = std::filesystem;

class ReadCommand : public ::testing::Test {
 protected:
  void SetUp() override {
    fake_list_usb_bootloader();
    chip.state = FakeChip::State::kLoader;
    chip.on_command = [this](const SentCommand& command, Bytes& reply) {
      if (command.id != kGetBootInfo && command.id != kReadJedecId) {
        reply = on_operation(command);
      }
    };
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    directory = fs::path(::testing::TempDir()) /
                (std::string("blisp_read_") + test->name());
    created = fs::create_directory(directory);
    ASSERT_TRUE(created);
    output = directory / "backup.bin";
    on_operation = [](const SentCommand& command) {
      EXPECT_EQ(command.id, BLISP_CMD_FLASH_READ);
      return ok_response(Bytes(read_u32(command.payload, 4), 0xA5));
    };
  }

  void TearDown() override {
    EXPECT_EQ(port.open_count, 0);
    if (created) {
      fs::remove_all(directory);
    }
  }

  blisp_return_t run(std::vector<std::string> arguments) {
    std::vector<char*> argv;
    for (auto& argument : arguments) {
      argv.push_back(argument.data());
    }
    argv.push_back(nullptr);
    EXPECT_EQ(cmd_read.args_init(), BLISP_OK);
    blisp_return_t ret = cmd_read.args_parse_exec(
        static_cast<int>(arguments.size()), argv.data());
    cmd_read.args_free();
    return ret;
  }

  blisp_return_t read_flash(const std::string& length = "4") {
    return run({"blisp", "read", "-c", "bl70x", "-l", length, output.string()});
  }

  std::string contents() const {
    std::ifstream file(output, std::ios::binary);
    EXPECT_TRUE(file.is_open());
    return {std::istreambuf_iterator<char>(file), {}};
  }

  void expect_only_output() const {
    ASSERT_TRUE(fs::exists(output));
    for (const auto& entry : fs::directory_iterator(directory)) {
      EXPECT_EQ(entry.path(), output);
    }
  }

  FakeSerialPort& port = fake_named_port("usb-isp");
  FakeChip chip{port, BLISP_CHIP_BL70X};
  // Answers every command after preparation.
  std::function<Bytes(const SentCommand&)> on_operation;
  fs::path directory;
  fs::path output;
  bool created = false;
};

TEST_F(ReadCommand, CreatesBinaryOutputFromRequestedRange) {
  on_operation = [](const SentCommand& command) {
    EXPECT_EQ(command.id, BLISP_CMD_FLASH_READ);
    EXPECT_EQ(read_u32(command.payload, 0), 0x1234u);
    EXPECT_EQ(read_u32(command.payload, 4), 4u);
    return ok_response({0, '\n', '\r', 0xFF});
  };
  ASSERT_EQ(run({"blisp", "read", "-c", "bl70x", "-s", "0x1234", "-l", "4",
                 output.string()}),
            BLISP_OK);
  EXPECT_EQ(contents(), std::string("\0\n\r\xFF", 4));
  expect_only_output();
}

TEST_F(ReadCommand, SaysWhetherTheDataWasVerified) {
  ::testing::internal::CaptureStdout();
  EXPECT_EQ(read_flash(), BLISP_OK);
  std::string text = ::testing::internal::GetCapturedStdout();
  EXPECT_NE(text.find("Reading 4 bytes at 0x00000000...\n"
                      "0b / 4 (0.00%)\n"
                      "4b / 4 (100.00%)\n"
                      "Read complete! The bl70x can't hash its flash, so the "
                      "data is not verified.\n"),
            std::string::npos)
      << text;

  chip.type = BLISP_CHIP_BL808;
  chip.state = FakeChip::State::kRom;
  chip.jedec_reply = {0xef, 0x60, 0x14, 0x80};
  chip.on_command = nullptr;
  ::testing::internal::CaptureStdout();
  EXPECT_EQ(run({"blisp", "read", "-c", "bl808", "-l", "4", output.string()}),
            BLISP_OK);
  text = ::testing::internal::GetCapturedStdout();
  EXPECT_NE(text.find("Read complete, the data matches the chip's SHA-256!\n"),
            std::string::npos)
      << text;
}

TEST_F(ReadCommand, ReplacesBackupOnlyAfterRead) {
  std::ofstream(output) << "original";
  on_operation = [this](const SentCommand&) {
    EXPECT_EQ(contents(), "original");
    return ok_response({'d', 'a', 't', 'a'});
  };
  ASSERT_EQ(read_flash(), BLISP_OK);
  EXPECT_EQ(contents(), "data");
  expect_only_output();
}

TEST_F(ReadCommand, ReplacesOnlyTheRequestedHardLink) {
  std::ofstream(output) << "original";
  const auto other_backup = directory / "other.bin";
  fs::create_hard_link(output, other_backup);
  ASSERT_EQ(read_flash(), BLISP_OK);
  EXPECT_EQ(contents(), std::string(4, static_cast<char>(0xA5)));
  EXPECT_FALSE(fs::equivalent(output, other_backup));
  std::ifstream file(other_backup);
  std::string original;
  ASSERT_TRUE(file >> original);
  EXPECT_EQ(original, "original");
}

TEST_F(ReadCommand, KeepsExistingBackupWhenSecondBlockFails) {
  std::ofstream(output) << "original";
  // The library writes each complete 64 KiB block before reading the next.
  constexpr uint32_t kBlockBytes = 64 * 1024;
  on_operation = [this](const SentCommand& command) {
    if (read_u32(command.payload, 0) >= kBlockBytes) {
      EXPECT_EQ(contents(), "original");
      return fail_response(0x0103);
    }
    return ok_response(Bytes(read_u32(command.payload, 4), 0xA5));
  };
  EXPECT_EQ(read_flash(std::to_string(kBlockBytes + 1)), BLISP_ERR_CHIP_ERR);
  EXPECT_EQ(contents(), "original");
  expect_only_output();
}

TEST_F(ReadCommand, LeavesNoFileOnFailure) {
  on_operation = [](const SentCommand&) { return fail_response(0x0103); };
  EXPECT_EQ(read_flash(), BLISP_ERR_CHIP_ERR);
  EXPECT_TRUE(fs::is_empty(directory));
}

TEST_F(ReadCommand, CleansUpWhenDestinationBecomesDirectory) {
  on_operation = [this](const SentCommand&) {
    EXPECT_TRUE(fs::create_directory(output));
    return ok_response(Bytes(4, 0xA5));
  };
  EXPECT_EQ(read_flash(), BLISP_ERR_CANT_OPEN_FILE);
  EXPECT_TRUE(fs::is_directory(output));
  expect_only_output();
}

#ifdef _WIN32
TEST_F(ReadCommand, RejectsDeviceNamesWithExtensions) {
  output = directory / "NUL.bin";
  EXPECT_EQ(read_flash(), BLISP_ERR_CANT_OPEN_FILE);
  EXPECT_TRUE(chip.operation_commands().empty());
  EXPECT_TRUE(fs::is_empty(directory));
}
#else
TEST_F(ReadCommand, RejectsLinksIncludingDanglingLinks) {
  const auto target = directory / "target";
  fs::create_symlink(target, output);
  EXPECT_EQ(read_flash(), BLISP_ERR_CANT_OPEN_FILE);
  EXPECT_FALSE(fs::exists(target));
  std::ofstream(target) << "original";
  EXPECT_EQ(read_flash(), BLISP_ERR_CANT_OPEN_FILE);
  EXPECT_TRUE(fs::is_symlink(output));
  EXPECT_EQ(contents(), "original");
  EXPECT_TRUE(chip.operation_commands().empty());
}

TEST_F(ReadCommand, RejectsFifoWithoutOpeningIt) {
  ASSERT_EQ(mkfifo(output.c_str(), 0600), 0);
  EXPECT_EQ(read_flash(), BLISP_ERR_CANT_OPEN_FILE);
  EXPECT_TRUE(fs::is_fifo(output));
  EXPECT_TRUE(chip.operation_commands().empty());
  expect_only_output();
}
#endif

TEST_F(ReadCommand, RejectsInvalidArgumentsAndPartialCommandNames) {
  for (const auto* name : {"bread", "reader"}) {
    EXPECT_EQ(run({"blisp", name, "-c", "bl70x", "-l", "4", output.string()}),
              BLISP_ERR_INVALID_COMMAND);
  }
  EXPECT_EQ(run({"blisp", "read", "-c", "bl70x", output.string()}),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(read_flash("0"), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(read_flash("-1"), BLISP_ERR_INVALID_COMMAND);
  for (const auto* option : {"-s", "-b"}) {
    EXPECT_EQ(run({"blisp", "read", "-c", "bl70x", option, "-1", "-l", "4",
                   output.string()}),
              BLISP_ERR_INVALID_COMMAND);
  }
  EXPECT_EQ(port.times_opened, 0);
  EXPECT_TRUE(fs::is_empty(directory));
}
