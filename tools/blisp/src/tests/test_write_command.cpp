// SPDX-License-Identifier: MIT
// Runs `blisp write` against a chip with emulated flash.
#include <gtest/gtest.h>
#include <algorithm>
#include <map>
#include <string>
#include <vector>
#include "bl60x_bl70x_boot_header.h"
#include "bl808_boot_header.h"
#include "fake_serial_port.h"
#include "firmware_files.h"

extern "C" {
#include "../cmd.h"
#include "../common.h"
#include "blisp_sha256.h"
}

static constexpr uint8_t kCmdReset = 0x21;
static constexpr uint8_t kCmdFlashErase = 0x30;
static constexpr uint8_t kCmdFlashWrite = 0x31;
static constexpr uint8_t kCmdFlashWriteCheck = 0x3A;
static constexpr uint8_t kCmdFlashXipReadSha = 0x3E;

static constexpr uint32_t kSectorSize = 0x1000;
static constexpr uint32_t kFlashSize = 0x40000;
// Marker for untouched flash.
static constexpr uint8_t kOldContents = 0xC3;

static FakeSerialPort* active_port;
static uint32_t sector_size_bytes;

extern "C" {
blisp_return_t blisp_common_init_device(struct blisp_device* device,
                                        struct arg_str*,
                                        struct arg_str* chip_type,
                                        uint32_t) {
  const std::map<std::string, struct blisp_chip*> chips = {
      {"bl60x", &blisp_chip_bl60x},
      {"bl70x", &blisp_chip_bl70x},
      {"bl808", &blisp_chip_bl808}};
  *device = open_fake_device(*active_port, *chips.at(chip_type->sval[0]));
  return BLISP_OK;
}

blisp_return_t blisp_common_prepare_flash(struct blisp_device* device,
                                          const char*,
                                          bool) {
  device->sector_size_bytes = sector_size_bytes;
  device->flash_limit_bytes = kFlashSize;
  return BLISP_OK;
}

void blisp_common_progress_callback(uint32_t, uint32_t) {}
}

class WriteCommand : public ::testing::Test {
 protected:
  void SetUp() override {
    active_port = &port;
    sector_size_bytes = kSectorSize;
    port.on_command = [this](const SentCommand& command) {
      return answer(command);
    };
  }

  Bytes answer(const SentCommand& command) {
    if (command.id == BLISP_CMD_GET_BOOTINFO) {
      return ok_response(Bytes(24, 0));
    }
    if (command.id == kCmdFlashErase) {
      uint32_t first = read_u32(command.payload, 0) / kSectorSize;
      uint32_t last = read_u32(command.payload, 4) / kSectorSize;
      std::fill(flash.begin() + first * kSectorSize,
                flash.begin() + (last + 1) * kSectorSize, 0xFF);
    } else if (command.id == kCmdFlashWrite) {
      std::copy(command.payload.begin() + 4, command.payload.end(),
                flash.begin() + read_u32(command.payload, 0));
      if (corrupt_address < flash.size()) {
        flash[corrupt_address] = kOldContents;
      }
    } else if (command.id == kCmdFlashXipReadSha) {
      Bytes digest(BLISP_SHA256_SIZE);
      struct blisp_sha256 sha;
      blisp_sha256_init(&sha);
      blisp_sha256_update(&sha, &flash[read_u32(command.payload, 0)],
                          read_u32(command.payload, 4));
      blisp_sha256_finish(&sha, digest.data());
      return ok_response(digest);
    }
    return ok_response();
  }

  blisp_return_t write(std::string chip, std::string path) {
    std::vector<std::string> arguments = {"blisp", "write",   "-c",
                                          chip,    "--reset", path};
    std::vector<char*> argv;
    for (std::string& argument : arguments) {
      argv.push_back(&argument[0]);
    }
    EXPECT_EQ(cmd_write.args_init(), BLISP_OK);
    blisp_return_t ret =
        cmd_write.args_parse_exec(static_cast<int>(argv.size()), argv.data());
    cmd_write.args_free();
    return ret;
  }

  // Collapse consecutive writes to check command order across platforms.
  Bytes command_ids() const {
    Bytes ids;
    for (const SentCommand& command : port.commands) {
      if (ids.empty() || ids.back() != command.id) {
        ids.push_back(command.id);
      }
    }
    return ids;
  }

  std::vector<std::pair<uint32_t, uint32_t>> erased_ranges() const {
    std::vector<std::pair<uint32_t, uint32_t>> ranges;
    for (const SentCommand& command : port.commands) {
      if (command.id == kCmdFlashErase) {
        ranges.emplace_back(read_u32(command.payload, 0),
                            read_u32(command.payload, 4));
      }
    }
    return ranges;
  }

  Bytes flash_at(uint32_t address, size_t length) const {
    return Bytes(flash.begin() + address, flash.begin() + address + length);
  }

  FakeSerialPort port;
  Bytes flash = Bytes(kFlashSize, kOldContents);
  // Simulate a stuck byte after each write. SIZE_MAX disables the fault.
  size_t corrupt_address = SIZE_MAX;
};

using Ranges = std::vector<std::pair<uint32_t, uint32_t>>;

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
  EXPECT_EQ(erased_ranges(), (Ranges{{0, 0x2FFF}}));
  EXPECT_EQ(flash[0x3000], kOldContents);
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
  EXPECT_EQ(erased_ranges(), (Ranges{{0, 351}, {0x1000, 0x1000 + 4999}}));
  EXPECT_EQ(flash[0x3000], kOldContents);
}

TEST_F(WriteCommand, VerifiesBl808BeforeReset) {
  TemporaryFile file(".bin", binary(Bytes(16, 0x5A)));
  ASSERT_EQ(write("bl808", file.path()), BLISP_OK);
  Bytes ids = command_ids();
  auto last_write = std::find(ids.rbegin(), ids.rend(), kCmdFlashWrite);
  auto last_sha = std::find(ids.rbegin(), ids.rend(), kCmdFlashXipReadSha);
  EXPECT_LT(last_sha, last_write);
  EXPECT_EQ(ids.back(), kCmdReset);
}

TEST_F(WriteCommand, FailsWithoutResetWhenBl808FirmwareDiffers) {
  TemporaryFile file(".bin", binary(Bytes(16, 0x5A)));
  corrupt_address = 0x1000 + 15;
  EXPECT_EQ(write("bl808", file.path()), BLISP_ERR_VERIFY_FAILED);
  Bytes ids = command_ids();
  EXPECT_EQ(std::count(ids.begin(), ids.end(), kCmdReset), 0);
}

TEST_F(WriteCommand, FailsWithoutResetWhenBl808HeaderDiffers) {
  TemporaryFile file(".bin", binary(Bytes(16, 0x5A)));
  corrupt_address = 0;
  EXPECT_EQ(write("bl808", file.path()), BLISP_ERR_VERIFY_FAILED);
  Bytes ids = command_ids();
  EXPECT_EQ(std::count(ids.begin(), ids.end(), kCmdReset), 0);
}

TEST_F(WriteCommand, RefusesOverlappingEraseSectors) {
  sector_size_bytes = 8192;
  TemporaryFile file(".bin", binary(Bytes(16, 0x5A)));
  EXPECT_EQ(write("bl808", file.path()), BLISP_ERR_FLASH_CONFIG);
  EXPECT_TRUE(port.commands.empty());
}

TEST_F(WriteCommand, MissingResetAckDoesNotFailProgramming) {
  port.on_command = [this](const SentCommand& command) {
    return command.id == kCmdReset ? Bytes{} : answer(command);
  };
  TemporaryFile file(".bin", binary(Bytes(16, 0x5A)));
  EXPECT_EQ(write("bl70x", file.path()), BLISP_OK);
  EXPECT_EQ(port.commands.back().id, kCmdReset);
}

TEST_F(WriteCommand, RefusesImagesBeforeErasing) {
  {
    TemporaryFile empty(".bin", "");
    EXPECT_NE(write("bl808", empty.path()), BLISP_OK);
    EXPECT_NE(write("bl60x", empty.path()), BLISP_OK);
  }
  {
    TemporaryFile header_only(".bin", binary(sdk_image(kBl808HeaderSize)));
    EXPECT_NE(write("bl808", header_only.path()), BLISP_OK);
  }
  TemporaryFile elsewhere(".hex", hex_section(0x58001000, {1}) + hex_end());
  EXPECT_NE(write("bl808", elsewhere.path()), BLISP_OK);
  EXPECT_TRUE(port.commands.empty());
}

TEST_F(WriteCommand, MovesBl60xAndBl70xImagesBehindHeader) {
  Bytes code(kSectorSize, 0x5A);
  TemporaryFile file(".bin", binary(code));
  for (const char* chip : {"bl60x", "bl70x"}) {
    port.commands.clear();
    flash.assign(kFlashSize, kOldContents);
    ASSERT_EQ(write(chip, file.path()), BLISP_OK);
    EXPECT_EQ(flash_at(0, 4), (Bytes{'B', 'F', 'N', 'P'}));
    EXPECT_EQ(
        flash_at(0, kBl60xBl70xHeaderSize),
        Bytes(kBl60xBl70xHeader, kBl60xBl70xHeader + kBl60xBl70xHeaderSize));
    EXPECT_EQ(flash_at(0x2000, code.size()), code);
    EXPECT_EQ(erased_ranges(), (Ranges{{0, 175}, {0x2000, 0x2FFF}}));
    EXPECT_EQ(flash[0x3000], kOldContents);
    // blisp uses write status rather than XIP SHA-256 on BL60x and BL70x.
    EXPECT_EQ(command_ids(),
              (Bytes{kCmdFlashErase, kCmdFlashWrite, kCmdFlashWriteCheck,
                     kCmdFlashErase, kCmdFlashWrite, kCmdFlashWriteCheck,
                     kCmdReset}));
  }
}

TEST_F(WriteCommand, ChecksWholeImageBeforeErasingGeneratedHeader) {
  TemporaryFile file(".bin", binary(Bytes(kFlashSize - 0x1000 + 1, 0x5a)));
  EXPECT_EQ(write("bl808", file.path()), BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(port.commands.empty());
}
