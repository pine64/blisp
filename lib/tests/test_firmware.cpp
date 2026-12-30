// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "bl60x_bl70x_boot_header.h"
#include "bl808_boot_header.h"
#include "firmware_files.h"

extern "C" {
#include "blisp_context.h"
#include "blisp_firmware.h"
#include "blisp_util.h"
#include "blisp_struct.h"
}

using Bytes = std::vector<uint8_t>;
using LogLines = std::vector<std::pair<blisp_log_level_t, std::string>>;

static Bytes to_bytes(const std::string& text) {
  return Bytes(text.begin(), text.end());
}

static Bytes read_fixture(const std::string& name) {
  std::ifstream file(SOURCE_DIR "/lib/tests/data/" + name, std::ios::binary);
  return Bytes(std::istreambuf_iterator<char>(file), {});
}

static void append_log(void* user_data,
                       blisp_log_level_t level,
                       const char* message) {
  static_cast<LogLines*>(user_data)->emplace_back(level, message);
}

class FirmwareTest : public ::testing::Test {
 protected:
  void SetUp() override {
    callbacks.user_data = &log;
    callbacks.log = append_log;
  }

  void expect_one_error(const std::string& part) {
    ASSERT_EQ(log.size(), 1u);
    EXPECT_EQ(log[0].first, BLISP_LOG_ERROR);
    EXPECT_NE(log[0].second.find(part), std::string::npos) << log[0].second;
    EXPECT_EQ(log[0].second.find('\n'), std::string::npos);
  }

  LogLines log;
  struct blisp_callbacks callbacks = {};
};

// Images

class FirmwareLoad : public FirmwareTest {
 protected:
  void TearDown() override { blisp_firmware_free(firmware); }

  // Copies `data` to a buffer of its exact size, so that AddressSanitizer sees
  // any read past the end, and frees it before the result is used.
  blisp_return_t load(blisp_firmware_format_t format,
                      const Bytes& data,
                      enum blisp_chip_type chip) {
    blisp_firmware_free(firmware);
    log.clear();
    // A failure must overwrite this.
    firmware = reinterpret_cast<struct blisp_firmware*>(&log);
    std::unique_ptr<uint8_t[]> input(new uint8_t[data.size()]);
    std::copy(data.begin(), data.end(), input.get());
    blisp_return_t ret = blisp_firmware_load(format, input.get(), data.size(),
                                             chip, &callbacks, &firmware);
    EXPECT_EQ(firmware == nullptr, ret != BLISP_OK);
    return ret;
  }

  void expect_rejected(blisp_firmware_format_t format,
                       const Bytes& data,
                       enum blisp_chip_type chip,
                       const std::string& reason) {
    EXPECT_EQ(load(format, data, chip), BLISP_ERR_INVALID_FILE);
    expect_one_error(reason);
  }

  void expect_no_header() {
    EXPECT_EQ(blisp_firmware_get_layout(firmware).header.length_bytes, 0u);
    EXPECT_EQ(blisp_firmware_get_header(firmware), nullptr);
  }

  void expect_header(const uint8_t* expected, size_t size) {
    struct blisp_flash_range range = blisp_firmware_get_layout(firmware).header;
    EXPECT_EQ(range.address, 0u);
    ASSERT_EQ(range.length_bytes, size);
    const uint8_t* header = blisp_firmware_get_header(firmware);
    ASSERT_NE(header, nullptr);
    EXPECT_EQ(Bytes(header, header + size), Bytes(expected, expected + size));
  }

  void expect_payload(uint32_t address, const Bytes& expected) {
    struct blisp_flash_range range =
        blisp_firmware_get_layout(firmware).payload;
    EXPECT_EQ(range.address, address);
    ASSERT_EQ(range.length_bytes, expected.size());
    const uint8_t* payload = blisp_firmware_get_payload(firmware);
    EXPECT_EQ(Bytes(payload, payload + range.length_bytes), expected);
  }

  struct blisp_firmware* firmware = nullptr;
};

TEST_F(FirmwareLoad, BinGetsHeaderOnBl60xAndBl70x) {
  const Bytes code = {1, 2, 3, 4, 5};
  for (auto chip : {BLISP_CHIP_BL60X, BLISP_CHIP_BL70X}) {
    ASSERT_EQ(load(BLISP_FIRMWARE_BIN, code, chip), BLISP_OK);
    EXPECT_EQ(blisp_firmware_get_chip(firmware), chip);
    EXPECT_EQ(blisp_firmware_get_dfu_suffix(firmware), nullptr);
    expect_header(kBl60xBl70xHeader, kBl60xBl70xHeaderSize);
    expect_payload(0x2000, code);
    EXPECT_TRUE(log.empty());
  }
}

TEST_F(FirmwareLoad, BinWithOwnHeaderIsWrittenAtZeroOnBl70x) {
  Bytes image(kBl60xBl70xHeader, kBl60xBl70xHeader + kBl60xBl70xHeaderSize);
  image.resize(0x2001, 0x5A);
  ASSERT_EQ(load(BLISP_FIRMWARE_BIN, image, BLISP_CHIP_BL70X), BLISP_OK);
  expect_no_header();
  expect_payload(0, image);
}

TEST_F(FirmwareLoad, BinGetsSdkHeaderOnBl808) {
  const Bytes code(kBl808HeaderCodeLength, 0x5A);
  ASSERT_EQ(load(BLISP_FIRMWARE_BIN, code, BLISP_CHIP_BL808), BLISP_OK);
  EXPECT_EQ(blisp_firmware_get_chip(firmware), BLISP_CHIP_BL808);
  expect_header(kBl808Header, kBl808HeaderSize);
  expect_payload(0x1000, code);
}

TEST_F(FirmwareLoad, BinIsPlacedLikeBl808OnBl606p) {
  const Bytes code(kBl808HeaderCodeLength, 0x5A);
  ASSERT_EQ(load(BLISP_FIRMWARE_BIN, code, BLISP_CHIP_BL606P), BLISP_OK);
  EXPECT_EQ(blisp_firmware_get_chip(firmware), BLISP_CHIP_BL606P);
  EXPECT_EQ(blisp_firmware_get_layout(firmware).header.length_bytes,
            kBl808HeaderSize);
  expect_payload(0x1000, code);
}

TEST_F(FirmwareLoad, HexWithOwnHeaderIsWrittenAtZeroOnBl808) {
  // Load addresses from SDK bsp/board/bl808dk/bl808_flash_m0.ld
  const Bytes header(kBl808Header, kBl808Header + kBl808HeaderSize);
  const Bytes code(kBl808HeaderCodeLength, 0x5A);
  Bytes expected = header;
  expected.resize(0x1000, 0);
  expected.insert(expected.end(), code.begin(), code.end());
  ASSERT_EQ(load(BLISP_FIRMWARE_HEX,
                 to_bytes(hex_section(0x57FFF000, header) +
                          hex_section(0x58000000, code) + hex_end()),
                 BLISP_CHIP_BL808),
            BLISP_OK);
  expect_no_header();
  expect_payload(0, expected);
}

TEST_F(FirmwareLoad, HexAboveFlashBaseIsWrittenInPlaceOnBl70x) {
  // test.hex holds 0x70 bytes at 0x230FFC00; flash is mapped at 0x23000000.
  ASSERT_EQ(
      load(BLISP_FIRMWARE_HEX, read_fixture("test.hex"), BLISP_CHIP_BL70X),
      BLISP_OK);
  expect_no_header();
  EXPECT_EQ(blisp_firmware_get_dfu_suffix(firmware), nullptr);
  struct blisp_firmware_layout layout = blisp_firmware_get_layout(firmware);
  EXPECT_EQ(layout.payload.address, 0xFFC00u);
  EXPECT_EQ(layout.payload.length_bytes, 0x70u);
  const uint8_t* payload = blisp_firmware_get_payload(firmware);
  EXPECT_EQ(Bytes(payload, payload + 4), (Bytes{0x40, 0x01, 0x96, 0x00}));
}

TEST_F(FirmwareLoad, HexAtFlashBaseGetsHeader) {
  ASSERT_EQ(load(BLISP_FIRMWARE_HEX,
                 to_bytes(hex_section(0x23000000, {1, 2, 3}) + hex_end()),
                 BLISP_CHIP_BL70X),
            BLISP_OK);
  expect_header(kBl60xBl70xHeader, kBl60xBl70xHeaderSize);
  expect_payload(0x2000, {1, 2, 3});
}

TEST_F(FirmwareLoad, DfuElementIsExtracted) {
  // UM0391: the element of 1337 bytes for 0x11223344 follows the 11 byte DfuSe
  // prefix, the 274 byte target prefix and its own 8 byte header.
  const Bytes file = read_fixture("test.dfu");
  const Bytes element(file.begin() + 293, file.begin() + 293 + 1337);
  ASSERT_EQ(load(BLISP_FIRMWARE_DFU, file, BLISP_CHIP_BL70X), BLISP_OK);
  expect_no_header();
  expect_payload(0x11223344, element);
  const auto* suffix = blisp_firmware_get_dfu_suffix(firmware);
  ASSERT_NE(suffix, nullptr);
  expect_dfu_suffix(*suffix);
  EXPECT_EQ(log, (LogLines{{BLISP_LOG_INFO, "Number DFU Targets: 1"}}));
}

TEST_F(FirmwareLoad, DfuSuffixIsOwnedByEachFirmware) {
  ASSERT_EQ(load(BLISP_FIRMWARE_DFU, read_fixture("test.dfu"),
                 BLISP_CHIP_BL70X),
            BLISP_OK);
  std::unique_ptr<struct blisp_firmware, decltype(&blisp_firmware_free)> first(
      firmware, blisp_firmware_free);
  firmware = nullptr;
  const auto* first_suffix = blisp_firmware_get_dfu_suffix(first.get());
  ASSERT_NE(first_suffix, nullptr);

  Bytes second = read_fixture("test.dfu");
  second[second.size() - 16] = 0x34;
  second[second.size() - 15] = 0x12;
  // bcdDevice = 0x1234; CRC independently computed with Python zlib.crc32 ^
  // 0xffffffff, rather than the parser implementation.
  const uint8_t crc[] = {0x40, 0xE1, 0x75, 0xC0};
  std::copy(std::begin(crc), std::end(crc), second.end() - 4);
  ASSERT_EQ(load(BLISP_FIRMWARE_DFU, second, BLISP_CHIP_BL70X), BLISP_OK);
  const auto* second_suffix = blisp_firmware_get_dfu_suffix(firmware);
  ASSERT_NE(second_suffix, nullptr);
  auto expected = kTestDfuSuffix;
  expected.bcdDevice = 0x1234;
  expected.dwCRC = 0xC075E140;
  expect_dfu_suffix(*second_suffix, expected);
  expect_dfu_suffix(*first_suffix);
}

TEST_F(FirmwareLoad, HexLineEndingsAreOptional) {
  const std::string records = hex_section(0x23000000, {1, 2, 3}) + hex_end();
  std::string crlf;
  for (char c : records) {
    crlf += c == '\n' ? std::string("\r\n") : std::string(1, c);
  }
  const std::string unterminated = records.substr(0, records.size() - 1);
  for (const std::string& text :
       {crlf, unterminated, unterminated + "\r", unterminated + '\0'}) {
    ASSERT_EQ(load(BLISP_FIRMWARE_HEX, to_bytes(text), BLISP_CHIP_BL70X),
              BLISP_OK);
    expect_payload(0x2000, {1, 2, 3});
  }
}

TEST_F(FirmwareLoad, RejectsHexCutInsideARecord) {
  const Bytes file = read_fixture("test.hex");
  const std::string text(file.begin(), file.end());
  // The first record only sets the base address.
  const size_t first_data_record = text.find('\n') + 1;
  for (size_t size = 1; size <= text.size(); size++) {
    size_t line = text.rfind('\n', size - 1);
    line = line == std::string::npos ? 0 : line + 1;
    // Between records, or complete but for the newline
    bool whole_records = line == size || text[size] == '\n';
    bool has_data = size > text.find('\n', first_data_record) - 1;
    blisp_return_t ret =
        load(BLISP_FIRMWARE_HEX, Bytes(file.begin(), file.begin() + size),
             BLISP_CHIP_BL70X);
    EXPECT_EQ(ret,
              whole_records && has_data ? BLISP_OK : BLISP_ERR_INVALID_FILE)
        << size;
  }
}

TEST_F(FirmwareLoad, RejectsTruncatedDfu) {
  const Bytes file = read_fixture("test.dfu");
  for (size_t size = 1; size < file.size(); size++) {
    expect_rejected(BLISP_FIRMWARE_DFU,
                    Bytes(file.begin(), file.begin() + size), BLISP_CHIP_BL70X,
                    "DFU");
  }
}

TEST_F(FirmwareLoad, ExplainsMalformedFiles) {
  const auto rejects_hex = [this](const std::string& text,
                                  const std::string& reason) {
    expect_rejected(BLISP_FIRMWARE_HEX, to_bytes(text), BLISP_CHIP_BL70X,
                    reason);
  };
  rejects_hex("not a hex file", "no data records");
  rejects_hex(":", "malformed Intel HEX record");
  rejects_hex(":FF000000", "malformed Intel HEX record");
  rejects_hex(":0100000001FF\n", "checksum");
  rejects_hex(hex_record(0x06, 0, {1}), "record type");
  rejects_hex(hex_section(0, {1}) + hex_section(UINT32_MAX, {2}), "128 MiB");

  // 8 bytes and a suffix that declares 5 bytes instead of 16. The CRC was
  // computed with Python zlib.crc32 ^ 0xffffffff.
  expect_rejected(
      BLISP_FIRMWARE_DFU,
      {'x',  'x',  'x',  'x',  'x', 'x', 'x', 'x',  0x01, 0x00, 0x02, 0x00,
       0x03, 0x00, 0x1a, 0x01, 'U', 'F', 'D', 0x05, 0x95, 0x35, 0xe9, 0x31},
      BLISP_CHIP_BL70X, "suffix length");
}

TEST_F(FirmwareLoad, ExplainsImagesThatDoNotFitTheLayout) {
  expect_rejected(BLISP_FIRMWARE_HEX,
                  to_bytes(hex_section(0x58001000, {1}) + hex_end()),
                  BLISP_CHIP_BL808,
                  "(1 bytes, start address 0x58001000): it has no boot header");
  expect_rejected(BLISP_FIRMWARE_BIN,
                  Bytes(kBl808Header, kBl808Header + kBl808HeaderSize),
                  BLISP_CHIP_BL808, "truncated");
}

TEST_F(FirmwareLoad, RejectsEmptyInput) {
  for (auto format :
       {BLISP_FIRMWARE_BIN, BLISP_FIRMWARE_HEX, BLISP_FIRMWARE_DFU}) {
    expect_rejected(format, {}, BLISP_CHIP_BL70X, "empty");
    log.clear();
    EXPECT_EQ(blisp_firmware_load(format, nullptr, 1, BLISP_CHIP_BL70X,
                                  &callbacks, &firmware),
              BLISP_ERR_INVALID_FILE);
    EXPECT_EQ(firmware, nullptr);
    expect_one_error("empty");
  }
}

// PineVoice partition.toml and the offsets in its factory flash headers.
TEST_F(FirmwareLoad, PlacesPartitionHeadersWithoutMovingCodeToFlashZero) {
  const Bytes code = {1, 2, 3, 4};
  for (auto chip : {BLISP_CHIP_BL606P, BLISP_CHIP_BL808}) {
    ASSERT_EQ(load(BLISP_FIRMWARE_BIN, code, chip), BLISP_OK);
    const auto check = [&](const char* name, uint32_t base, uint32_t payload,
                           uint32_t group) {
      ASSERT_EQ(blisp_firmware_place_partition(firmware, name, base), BLISP_OK);
      EXPECT_EQ(blisp_firmware_get_layout(firmware).header.address, base);
      expect_payload(payload, code);
      struct bl808_bootheader_t header;
      memcpy(&header, blisp_firmware_get_header(firmware), sizeof(header));
      EXPECT_EQ(header.basic_cfg.group_image_offset, group);
      EXPECT_EQ(header.crc32, crc32_calculate(&header, sizeof(header) - 4));
    };
    check("boot2", 0, 0x2000, 0x2000);
    check("fw", 0x10000, 0x11000, 0x1000);
    check("mfg", 0x77C000, 0x77D000, 0x77D000);
    EXPECT_EQ(blisp_firmware_place_partition(firmware, "fw", UINT32_MAX),
              BLISP_ERR_INVALID_COMMAND);
    expect_payload(0x77D000, code);
  }
  for (auto chip : {BLISP_CHIP_BL60X, BLISP_CHIP_BL70X}) {
    ASSERT_EQ(load(BLISP_FIRMWARE_BIN, code, chip), BLISP_OK);
    ASSERT_EQ(blisp_firmware_place_partition(firmware, "fw", 0x10000), BLISP_OK);
    expect_payload(0x11000, code);
  }
  ASSERT_EQ(load(BLISP_FIRMWARE_HEX,
                 to_bytes(hex_section(0x3000, code) + hex_end()),
                 BLISP_CHIP_BL70X), BLISP_OK);
  EXPECT_EQ(blisp_firmware_place_partition(firmware, "fw", 0),
            BLISP_ERR_INVALID_COMMAND);
  expect_payload(0x3000, code);
}

TEST_F(FirmwareLoad, RejectsUnsupportedChips) {
  EXPECT_EQ(load(BLISP_FIRMWARE_BIN, {1}, BLISP_CHIP_BL61X),
            BLISP_ERR_INVALID_CHIP_TYPE);
  expect_one_error("BL60x, BL70x, BL606P and BL808");
}

TEST_F(FirmwareLoad, RejectsMissingResultPointer) {
  const uint8_t data = 1;
  EXPECT_EQ(blisp_firmware_load(BLISP_FIRMWARE_BIN, &data, 1, BLISP_CHIP_BL70X,
                                &callbacks, nullptr),
            BLISP_ERR_INVALID_COMMAND);
}

TEST_F(FirmwareLoad, NullFirmwareHasNoDfuSuffix) {
  EXPECT_EQ(blisp_firmware_get_dfu_suffix(nullptr), nullptr);
  blisp_firmware_free(nullptr);
}

TEST_F(FirmwareLoad, RestoresPreviousCallbacks) {
  LogLines outer_log;
  struct blisp_callbacks outer = {};
  outer.user_data = &outer_log;
  outer.log = append_log;
  const struct blisp_callbacks* original = blisp_context_swap(&outer);
  EXPECT_EQ(load(BLISP_FIRMWARE_BIN, {1}, BLISP_CHIP_BL70X), BLISP_OK);
  EXPECT_EQ(blisp_context_swap(&outer), &outer);
  EXPECT_NE(load(BLISP_FIRMWARE_HEX, {1}, BLISP_CHIP_BL70X), BLISP_OK);
  EXPECT_EQ(blisp_context_swap(original), &outer);
  EXPECT_TRUE(outer_log.empty());
}

TEST_F(FirmwareLoad, ReportsOnStderrWithoutCallbacks) {
  const uint8_t data = 1;
  ::testing::internal::CaptureStderr();
  blisp_return_t ret = blisp_firmware_load(
      BLISP_FIRMWARE_HEX, &data, 1, BLISP_CHIP_BL70X, nullptr, &firmware);
  const std::string error = ::testing::internal::GetCapturedStderr();
  EXPECT_EQ(ret, BLISP_ERR_INVALID_FILE);
  EXPECT_NE(error.find("Intel HEX"), std::string::npos) << error;
  EXPECT_EQ(error.back(), '\n');
}

// Flash config

class FlashConfigParse : public FirmwareTest {
 protected:
  void SetUp() override {
    FirmwareTest::SetUp();
    original = blisp_context_swap(&callbacks);
    std::memset(&config, 0xA5, sizeof(config));
  }
  void TearDown() override { blisp_context_swap(original); }

  blisp_return_t parse(const char* name, const Bytes& data) {
    log.clear();
    std::unique_ptr<uint8_t[]> input(new uint8_t[data.size()]);
    std::copy(data.begin(), data.end(), input.get());
    return blisp_flash_config_parse(name, input.get(), data.size(), &config);
  }

  bool config_is_untouched() const {
    const auto* bytes = reinterpret_cast<const uint8_t*>(&config);
    return std::all_of(bytes, bytes + sizeof(config),
                       [](uint8_t byte) { return byte == 0xA5; });
  }

  struct bl808_spi_flash_cfg_t config;
  const struct blisp_callbacks* original = nullptr;
};

TEST_F(FlashConfigParse, AcceptsOnlyTheWholeFile) {
  const Bytes file = read_fixture("test.conf");
  ASSERT_EQ(file.back(), '\n');
  for (size_t size = 0; size + 1 < file.size(); size++) {
    ASSERT_EQ(parse("test.conf", Bytes(file.begin(), file.begin() + size)),
              BLISP_ERR_INVALID_FILE)
        << size;
    expect_one_error("test.conf:");
  }
  EXPECT_TRUE(config_is_untouched());

  // The final newline is optional. Values are those written in test.conf.
  ASSERT_EQ(parse("test.conf", Bytes(file.begin(), file.end() - 1)), BLISP_OK);
  EXPECT_EQ(config.ioMode, 0x04);
  EXPECT_EQ(config.mid, 0xEF);
  EXPECT_EQ(config.pageSize, 256);
  EXPECT_EQ(config.timeCe, 0x80E8);
  EXPECT_EQ(config.qeData, 0);
  EXPECT_TRUE(log.empty());
}

TEST_F(FlashConfigParse, ReportsNameAndLine) {
  const Bytes text = to_bytes("[FLASH_CFG]\nmfg_id=256");
  EXPECT_EQ(parse("W25Q128.conf", text), BLISP_ERR_INVALID_FILE);
  expect_one_error("W25Q128.conf:2: value '256' of key 'mfg_id'");
  EXPECT_EQ(parse(nullptr, text), BLISP_ERR_INVALID_FILE);
  expect_one_error("flash config:2: ");
}

TEST_F(FlashConfigParse, HandlesMissingArguments) {
  EXPECT_EQ(blisp_flash_config_parse("x", nullptr, 5, &config),
            BLISP_ERR_INVALID_FILE);
  expect_one_error("x: no [FLASH_CFG] section");
  EXPECT_TRUE(config_is_untouched());
  EXPECT_EQ(blisp_flash_config_parse("x", nullptr, 0, nullptr),
            BLISP_ERR_INVALID_COMMAND);
}
