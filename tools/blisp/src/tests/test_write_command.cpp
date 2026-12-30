// SPDX-License-Identifier: MIT
// Runs `blisp write` against a chip with emulated flash.
#include <gtest/gtest.h>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <vector>
#include "bl60x_bl70x_boot_header.h"
#include "bl808_boot_header.h"
#include "fake_chip.h"
#include "firmware_files.h"

extern "C" {
#include "../cmd.h"
}

// The JEDEC capacity code 0x12 stands for 256 KiB.
static constexpr uint32_t kCapacity = 0x40000;
static const char kTestConf[] = SOURCE_DIR "/lib/tests/data/test.conf";
// Marker for untouched flash.
static constexpr uint8_t kOldContents = 0xC3;

class WriteCommand : public ::testing::Test {
 protected:
  void SetUp() override { fake_list_usb_bootloader(); }

  // Run `blisp write` on a new chip that needs no handshake or loader.
  blisp_return_t write(const std::string& chip_name,
                       const std::string& path,
                       std::vector<std::string> options = {}) {
    enum blisp_chip_type type = chip_name == "bl60x"   ? BLISP_CHIP_BL60X
                                : chip_name == "bl70x" ? BLISP_CHIP_BL70X
                                                       : BLISP_CHIP_BL808;
    FakeSerialPort& port =
        fake_named_port(type == BLISP_CHIP_BL60X ? "uart" : "usb-isp");
    port = FakeSerialPort();
    chip = std::make_unique<FakeChip>(port, type);
    chip->state = type == BLISP_CHIP_BL808 ? FakeChip::State::kRom
                                           : FakeChip::State::kLoader;
    chip->jedec_reply = {0xef, 0x40, 0x12, 0x80};
    chip->on_command = [this](const SentCommand& command, Bytes& reply) {
      if (command.id == kFlashWrite && corrupt_address < kCapacity) {
        chip->flash[corrupt_address] = kOldContents;
      }
      if (command.id == kReset && lose_reset_ack) {
        reply.clear();
      }
    };

    std::vector<std::string> arguments = {"blisp", "write",   "-c",
                                          chip_name, "--reset", path};
    if (type == BLISP_CHIP_BL60X) {
      options.insert(options.end(), {"-p", "uart"});
    } else if (type == BLISP_CHIP_BL808 && options.empty()) {
      options = {"--allow-default-flash-config"};
    }
    arguments.insert(arguments.end(), options.begin(), options.end());
    std::vector<char*> argv;
    for (std::string& argument : arguments) {
      argv.push_back(&argument[0]);
    }
    argv.push_back(nullptr);
    EXPECT_EQ(cmd_write.args_init(), BLISP_OK);
    ::testing::internal::CaptureStdout();
    ::testing::internal::CaptureStderr();
    blisp_return_t ret = cmd_write.args_parse_exec(
        static_cast<int>(arguments.size()), argv.data());
    output = ::testing::internal::GetCapturedStdout();
    error = ::testing::internal::GetCapturedStderr();
    cmd_write.args_free();
    EXPECT_EQ(port.open_count, 0);
    return ret;
  }

  // Collapse consecutive writes to check command order across platforms.
  Bytes command_ids() const {
    Bytes ids;
    for (const SentCommand& command : chip->operation_commands()) {
      if (ids.empty() || ids.back() != command.id) {
        ids.push_back(command.id);
      }
    }
    return ids;
  }

  Bytes flash_at(uint32_t address, size_t length) const {
    auto start = chip->flash.begin() + address;
    return Bytes(start, start + length);
  }

  std::unique_ptr<FakeChip> chip;
  std::string output;
  std::string error;
  bool lose_reset_ack = false;
  // Simulate a stuck byte after each write. SIZE_MAX disables the fault.
  size_t corrupt_address = SIZE_MAX;
};

using Ranges = std::vector<std::pair<uint32_t, uint32_t>>;

static std::string read_test_conf() {
  std::ifstream file(kTestConf, std::ios::binary);
  return {std::istreambuf_iterator<char>(file), {}};
}

static bool ends_with(const std::string& text, const std::string& end) {
  return text.size() >= end.size() &&
         text.compare(text.size() - end.size(), end.size(), end) == 0;
}

static Bytes sdk_image(size_t length) {
  Bytes image(kBl808Header, kBl808Header + kBl808HeaderSize);
  image.resize(length, 0x5A);
  return image;
}

TEST_F(WriteCommand, WritesBl808ImageUnmodified) {
  Bytes image = sdk_image(0x3000);
  TemporaryFile file(".bin", binary(image));
  ASSERT_EQ(write("bl808", file.path()), BLISP_OK);
  EXPECT_EQ(flash_at(0, image.size()), image);
  EXPECT_EQ(chip->erased, (Ranges{{0, 0x2FFF}}));
  EXPECT_EQ(flash_at(0x3000, 1), Bytes{kOldContents});
}

TEST_F(WriteCommand, WritesBl808HexWithHeaderSection) {
  Bytes header(kBl808Header, kBl808Header + kBl808HeaderSize);
  Bytes code(5000, 0x5A);
  TemporaryFile file(".hex", hex_section(0x57FFF000, header) +
                                 hex_section(0x58000000, code) + hex_end());
  ASSERT_EQ(write("bl808", file.path()), BLISP_OK);
  EXPECT_EQ(flash_at(0, header.size()), header);
  EXPECT_EQ(flash_at(0x1000, code.size()), code);
}

TEST_F(WriteCommand, AddsHeaderToBl808Code) {
  Bytes header(kBl808Header, kBl808Header + kBl808HeaderSize);
  Bytes code(kBl808HeaderCodeLength, 0x5A);
  TemporaryFile file(".bin", binary(code));
  ASSERT_EQ(write("bl808", file.path()), BLISP_OK);
  EXPECT_EQ(flash_at(0, header.size()), header);
  EXPECT_EQ(flash_at(0x1000, code.size()), code);
  EXPECT_EQ(chip->erased, (Ranges{{0, 351}, {0x1000, 0x1000 + 4999}}));
  EXPECT_EQ(flash_at(0x3000, 1), Bytes{kOldContents});
}

TEST_F(WriteCommand, VerifiesBl808BeforeReset) {
  TemporaryFile file(".bin", binary(Bytes(16, 0x5A)));
  ASSERT_EQ(write("bl808", file.path()), BLISP_OK);
  Bytes ids = command_ids();
  auto last_write = std::find(ids.rbegin(), ids.rend(), kFlashWrite);
  auto last_sha = std::find(ids.rbegin(), ids.rend(), kXipReadSha);
  EXPECT_LT(last_sha, last_write);
  EXPECT_EQ(ids.back(), kReset);
}

TEST_F(WriteCommand, FailsWithoutResetWhenBl808FirmwareDiffers) {
  TemporaryFile file(".bin", binary(Bytes(16, 0x5A)));
  corrupt_address = 0x1000 + 15;
  EXPECT_EQ(write("bl808", file.path()), BLISP_ERR_VERIFY_FAILED);
  Bytes ids = command_ids();
  EXPECT_EQ(std::count(ids.begin(), ids.end(), kReset), 0);
}

TEST_F(WriteCommand, FailsWithoutResetWhenBl808HeaderDiffers) {
  TemporaryFile file(".bin", binary(Bytes(16, 0x5A)));
  corrupt_address = 0;
  EXPECT_EQ(write("bl808", file.path()), BLISP_ERR_VERIFY_FAILED);
  Bytes ids = command_ids();
  EXPECT_EQ(std::count(ids.begin(), ids.end(), kReset), 0);
}

TEST_F(WriteCommand, RefusesOverlappingEraseSectors) {
  std::string conf = read_test_conf();
  const std::string sector_4k = "\nsector_size=4\n";
  ASSERT_NE(conf.find(sector_4k), std::string::npos);
  conf.replace(conf.find(sector_4k), sector_4k.size(), "\nsector_size=8\n");
  TemporaryFile config(".conf", conf);
  TemporaryFile file(".bin", binary(Bytes(16, 0x5A)));
  EXPECT_EQ(write("bl808", file.path(), {"--flash-config", config.path()}),
            BLISP_ERR_FLASH_CONFIG);
  EXPECT_EQ(error, "Boot header and firmware share an erase sector.\n");
  EXPECT_TRUE(chip->operation_commands().empty());
}

TEST_F(WriteCommand, MissingResetAckDoesNotFailProgramming) {
  lose_reset_ack = true;
  TemporaryFile file(".bin", binary(Bytes(16, 0x5A)));
  EXPECT_EQ(write("bl70x", file.path()), BLISP_OK);
  EXPECT_EQ(chip->port.commands.back().id, kReset);
}

TEST_F(WriteCommand, RefusesImagesBeforeErasing) {
  {
    TemporaryFile empty(".bin", "");
    EXPECT_NE(write("bl808", empty.path()), BLISP_OK);
    EXPECT_TRUE(chip->operation_commands().empty());
    EXPECT_NE(write("bl60x", empty.path()), BLISP_OK);
    EXPECT_TRUE(chip->operation_commands().empty());
  }
  {
    TemporaryFile header_only(".bin", binary(sdk_image(kBl808HeaderSize)));
    EXPECT_NE(write("bl808", header_only.path()), BLISP_OK);
    EXPECT_TRUE(chip->operation_commands().empty());
  }
  TemporaryFile elsewhere(".hex", hex_section(0x58001000, {1}) + hex_end());
  EXPECT_NE(write("bl808", elsewhere.path()), BLISP_OK);
  EXPECT_TRUE(chip->operation_commands().empty());
}

TEST_F(WriteCommand, MovesBl60xAndBl70xImagesBehindHeader) {
  Bytes code(kSectorSize, 0x5A);
  TemporaryFile file(".bin", binary(code));
  for (const char* chip_name : {"bl60x", "bl70x"}) {
    ASSERT_EQ(write(chip_name, file.path()), BLISP_OK);
    EXPECT_EQ(flash_at(0, 4), (Bytes{'B', 'F', 'N', 'P'}));
    EXPECT_EQ(
        flash_at(0, kBl60xBl70xHeaderSize),
        Bytes(kBl60xBl70xHeader, kBl60xBl70xHeader + kBl60xBl70xHeaderSize));
    EXPECT_EQ(flash_at(0x2000, code.size()), code);
    EXPECT_EQ(chip->erased, (Ranges{{0, 175}, {0x2000, 0x2FFF}}));
    EXPECT_EQ(flash_at(0x3000, 1), Bytes{kOldContents});
    // blisp uses write status rather than XIP SHA-256 on BL60x and BL70x.
    EXPECT_EQ(command_ids(),
              (Bytes{kFlashErase, kFlashWrite, kFlashWriteCheck,
                     kFlashErase, kFlashWrite, kFlashWriteCheck,
                     kReset}));
  }
}

TEST_F(WriteCommand, ChecksWholeImageBeforeErasingGeneratedHeader) {
  TemporaryFile file(".bin", binary(Bytes(kCapacity - 0x1000 + 1, 0x5a)));
  EXPECT_EQ(write("bl808", file.path()), BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(chip->operation_commands().empty());
}

TEST_F(WriteCommand, PrintsEachStep) {
  TemporaryFile file(".bin", binary(Bytes(16, 0x5A)));
  ASSERT_EQ(write("bl70x", file.path()), BLISP_OK);
  EXPECT_TRUE(ends_with(output,
                        "Input file identified as a .bin file\n"
                        "Flashing the boot header, 176 bytes @ 0x00000000...\n"
                        "Flashing the firmware, 16 bytes @ 0x00002000...\n"
                        "0b / 16 (0.00%)\n"
                        "16b / 16 (100.00%)\n"
                        "Program OK!\n"
                        "Resetting the chip.\n"
                        "Flash complete!\n"))
      << output;
  EXPECT_EQ(error, "");

  ASSERT_EQ(write("bl808", file.path()), BLISP_OK);
  EXPECT_TRUE(ends_with(output,
                        "Flashing the firmware, 16 bytes @ 0x00001000...\n"
                        "0b / 16 (0.00%)\n"
                        "16b / 16 (100.00%)\n"
                        "Verification OK!\n"
                        "Resetting the chip.\n"
                        "Flash complete!\n"))
      << output;
}

TEST_F(WriteCommand, ExplainsRefusedImages) {
  TemporaryFile malformed(".hex", "nothex\n");
  EXPECT_EQ(write("bl70x", malformed.path()), BLISP_ERR_UNKNOWN);
  EXPECT_EQ(error, "Failed to parse " + malformed.path() + ", ret: -8193\n");
  EXPECT_TRUE(chip->operation_commands().empty());

  TemporaryFile empty(".bin", "");
  EXPECT_EQ(write("bl70x", empty.path()), BLISP_ERR_UNKNOWN);
  EXPECT_EQ(error, "Cannot flash " + empty.path() +
                       " (0 bytes, start address 0x00000000): it contains no "
                       "data.\n");
  EXPECT_TRUE(chip->operation_commands().empty());
}

TEST_F(WriteCommand, ReportsMissingImageBeforeOpeningThePort) {
  EXPECT_EQ(write("bl70x", "missing.bin"), BLISP_ERR_CANT_OPEN_FILE);
  EXPECT_EQ(error, "Input firmware not found: missing.bin\n");
  EXPECT_EQ(chip->port.times_opened, 0);
}

TEST_F(WriteCommand, ReportsUnreadableFlashConfigBeforeSending) {
  TemporaryFile file(".bin", "data");
  EXPECT_EQ(write("bl808", file.path(), {"--flash-config", "missing.conf"}),
            BLISP_ERR_CANT_OPEN_FILE);
  EXPECT_EQ(error,
            "Could not open flash config file missing.conf for reading\n");
  EXPECT_TRUE(chip->port.commands.empty());

  TemporaryFile config(".conf", "[FLASH_CFG]\nmfg_id=0xef\n");
  EXPECT_EQ(write("bl808", file.path(), {"--flash-config", config.path()}),
            BLISP_ERR_UNKNOWN);
  EXPECT_EQ(error.find(config.path() + ": missing keys: io_mode"), 0u) << error;
  EXPECT_TRUE(chip->port.commands.empty());
}

TEST_F(WriteCommand, RejectsFlashConfigForOtherChips) {
  TemporaryFile file(".bin", "data");
  // The chip matters even if the file does not exist.
  for (const std::string config : {kTestConf, "missing.conf"}) {
    EXPECT_EQ(write("bl70x", file.path(), {"--flash-config", config}),
              BLISP_ERR_INVALID_CHIP_TYPE);
    EXPECT_EQ(error, "Flash config file " + config +
                         " can't be used: flash config files are only "
                         "supported for the bl808 and bl606p, not for the "
                         "bl70x.\n");
    EXPECT_TRUE(chip->port.commands.empty());
  }
}

TEST_F(WriteCommand, RejectsConflictingFlashOptions) {
  TemporaryFile file(".bin", "data");
  const std::string expected =
      "--allow-default-flash-config requires bl808 or bl606p and cannot be "
      "combined with --flash-config.\n";
  EXPECT_EQ(write("bl808", file.path(),
                  {"--allow-default-flash-config", "--flash-config",
                   kTestConf}),
            BLISP_ERR_FLASH_CONFIG);
  EXPECT_EQ(error, expected);
  EXPECT_TRUE(chip->port.commands.empty());
  EXPECT_EQ(write("bl70x", file.path(), {"--allow-default-flash-config"}),
            BLISP_ERR_FLASH_CONFIG);
  EXPECT_EQ(error, expected);
  EXPECT_TRUE(chip->port.commands.empty());
}

TEST_F(WriteCommand, SuggestsFlashOptionsForUnknownFlash) {
  TemporaryFile file(".bin", "data");
  // An explicit default baud rate, so that no flash option is added
  EXPECT_EQ(write("bl808", file.path(), {"-b", "460800"}),
            BLISP_ERR_FLASH_CONFIG);
  EXPECT_TRUE(ends_with(
      error, "Use --flash-config <file> or --allow-default-flash-config.\n"))
      << error;
  EXPECT_EQ(chip->port.commands.back().id, kReadJedecId);
}
