// SPDX-License-Identifier: MIT
// The real parsers and a session together, from file contents to flash.
#include <gtest/gtest.h>
#include <algorithm>
#include <fstream>
#include <iterator>
#include <string>
#include "bl60x_bl70x_boot_header.h"
#include "bl808_boot_header.h"
#include "fake_chip.h"
#include "firmware_files.h"

extern "C" {
#include "blisp_session.h"
}

using Ranges = std::vector<std::pair<uint32_t, uint32_t>>;

static Bytes read_test_conf() {
  std::ifstream file(SOURCE_DIR "/lib/tests/data/test.conf", std::ios::binary);
  return Bytes(std::istreambuf_iterator<char>(file), {});
}

static Bytes to_bytes(const std::string& text) {
  return Bytes(text.begin(), text.end());
}

class SessionFirmware : public ::testing::Test {
 protected:
  void TearDown() override {
    blisp_firmware_free(firmware);
    blisp_session_close(session);
    EXPECT_EQ(chip.port.open_count, 0);
    chip.port = FakeSerialPort();
  }

  void open(enum blisp_chip_type type) {
    chip.type = type;
    struct blisp_session_options options = {};
    options.chip = type;
    options.port_name = "usb-isp";
    options.baud_rate = 460800;
    ASSERT_EQ(blisp_session_open(&options, &session), BLISP_OK);
  }

  void open_and_prepare(enum blisp_chip_type type) {
    open(type);
    if (type == BLISP_CHIP_BL808) {
      chip.jedec_reply = {0xef, 0x60, 0x14, 0x80};
    }
    ASSERT_EQ(blisp_session_prepare(session, nullptr), BLISP_OK);
  }

  blisp_return_t load(blisp_firmware_format_t format, const Bytes& data) {
    return blisp_firmware_load(format, data.data(), data.size(), chip.type,
                               nullptr, &firmware);
  }

  blisp_return_t write() {
    return blisp_session_write_firmware(session, firmware, &verified);
  }

  Bytes flash_at(uint32_t address, size_t size) const {
    auto start = chip.flash.begin() + address;
    return Bytes(start, start + size);
  }

  FakeChip chip{fake_named_port("usb-isp"), BLISP_CHIP_BL70X};
  struct blisp_session* session = nullptr;
  struct blisp_firmware* firmware = nullptr;
  bool verified = false;
};

TEST_F(SessionFirmware, WritesBl70xBinBehindGeneratedHeader) {
  open_and_prepare(BLISP_CHIP_BL70X);
  const Bytes code(5000, 0x5A);
  ASSERT_EQ(load(BLISP_FIRMWARE_BIN, code), BLISP_OK);
  verified = true;
  ASSERT_EQ(write(), BLISP_OK);
  EXPECT_FALSE(verified);
  EXPECT_EQ(
      flash_at(0, kBl60xBl70xHeaderSize),
      Bytes(kBl60xBl70xHeader, kBl60xBl70xHeader + kBl60xBl70xHeaderSize));
  EXPECT_EQ(flash_at(0x2000, code.size()), code);
  EXPECT_EQ(chip.erased, (Ranges{{0, 175}, {0x2000, 0x2000 + 4999}}));
}

TEST_F(SessionFirmware, WritesBl808BinBehindGeneratedHeader) {
  open_and_prepare(BLISP_CHIP_BL808);
  const Bytes code(kBl808HeaderCodeLength, 0x5A);
  ASSERT_EQ(load(BLISP_FIRMWARE_BIN, code), BLISP_OK);
  ASSERT_EQ(write(), BLISP_OK);
  EXPECT_TRUE(verified);
  EXPECT_EQ(flash_at(0, kBl808HeaderSize),
            Bytes(kBl808Header, kBl808Header + kBl808HeaderSize));
  EXPECT_EQ(flash_at(0x1000, code.size()), code);
}

TEST_F(SessionFirmware, WritesBl808HexWithItsOwnHeader) {
  open_and_prepare(BLISP_CHIP_BL808);
  // Load addresses from SDK bsp/board/bl808dk/bl808_flash_m0.ld
  const Bytes header(kBl808Header, kBl808Header + kBl808HeaderSize);
  const Bytes code(kBl808HeaderCodeLength, 0x5A);
  ASSERT_EQ(load(BLISP_FIRMWARE_HEX,
                 to_bytes(hex_section(0x57FFF000, header) +
                          hex_section(0x58000000, code) + hex_end())),
            BLISP_OK);
  ASSERT_EQ(write(), BLISP_OK);
  EXPECT_TRUE(verified);
  EXPECT_EQ(flash_at(0, header.size()), header);
  EXPECT_EQ(flash_at(0x1000, code.size()), code);
  EXPECT_EQ(chip.erased.size(), 1u);
}

TEST_F(SessionFirmware, RejectedImagesEraseNothing) {
  open_and_prepare(BLISP_CHIP_BL808);
  // Malformed, so there is nothing to pass to the session
  EXPECT_EQ(load(BLISP_FIRMWARE_HEX, to_bytes("nothex\n")),
            BLISP_ERR_INVALID_FILE);
  EXPECT_EQ(write(), BLISP_ERR_INVALID_COMMAND);

  // Valid, but one byte longer than the space behind its header
  ASSERT_EQ(load(BLISP_FIRMWARE_BIN, Bytes(kFlashSize - 0x1000 + 1, 0x5A)),
            BLISP_OK);
  EXPECT_EQ(write(), BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(chip.operation_commands().empty());
}

TEST_F(SessionFirmware, RejectsFirmwareLoadedForAnotherChip) {
  open_and_prepare(BLISP_CHIP_BL70X);
  const Bytes code(16, 0x5A);
  ASSERT_EQ(blisp_firmware_load(BLISP_FIRMWARE_BIN, code.data(), code.size(),
                                BLISP_CHIP_BL60X, nullptr, &firmware),
            BLISP_OK);
  EXPECT_EQ(write(), BLISP_ERR_INVALID_CHIP_TYPE);
  EXPECT_TRUE(chip.operation_commands().empty());
}

TEST_F(SessionFirmware, UsesConfigFileInsteadOfBuiltInConfig) {
  // test.conf sets clkInvert, the fourth byte after the four interface bytes,
  // to 0x3f. The built-in ef7015 entry uses 0x3d.
  constexpr size_t kClkInvertOffset = 4 + 3;
  open(BLISP_CHIP_BL808);
  chip.jedec_reply = {0xef, 0x70, 0x15, 0x80};
  ASSERT_EQ(blisp_session_prepare(session, nullptr), BLISP_OK);
  EXPECT_EQ(chip.port.commands.back().payload.at(kClkInvertOffset), 0x3d);

  const Bytes conf = read_test_conf();
  struct blisp_flash_options options = {};
  options.config_name = "test.conf";
  options.config_data = conf.data();
  options.config_size_bytes = conf.size();
  chip.port.commands.clear();
  ASSERT_EQ(blisp_session_prepare(session, &options), BLISP_OK);
  EXPECT_EQ(chip.command_ids(), (Bytes{kGetBootInfo, kSetClock, kSetFlashPara,
                                       kReadJedecId, kSetFlashPara}));
  EXPECT_EQ(chip.port.commands.back().payload.at(kClkInvertOffset), 0x3f);
}

TEST_F(SessionFirmware, InvalidConfigFileSendsNothing) {
  open(BLISP_CHIP_BL808);
  const Bytes conf = to_bytes("[FLASH_CFG]\nmfg_id=0xef\n");
  struct blisp_flash_options options = {};
  options.config_data = conf.data();
  options.config_size_bytes = conf.size();
  EXPECT_EQ(blisp_session_prepare(session, &options), BLISP_ERR_INVALID_FILE);
  EXPECT_TRUE(chip.port.commands.empty());
}
