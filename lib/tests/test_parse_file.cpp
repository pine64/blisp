// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <cstdlib>
#include <memory>
#include "firmware_files.h"
#include "firmware_image.h"
#include "parse_file.h"

static constexpr uint32_t kBl60xFlashMap = 0x23000000;
static constexpr uint32_t kBl808FlashMap = 0x58000000;

class ParseFile : public ::testing::Test {
 protected:
  void TearDown() override { free(parsed.payload); }

  int parse(const std::string& extension,
            const std::string& contents,
            uint32_t flash_map_address) {
    TemporaryFile file(extension, contents);
    return parse_firmware_file(file.path().c_str(), flash_map_address, &parsed);
  }

  int parse_hex_at(uint32_t address, uint32_t flash_map_address) {
    return parse(".hex", hex_section(address, {1, 2, 3}) + hex_end(),
                 flash_map_address);
  }

  parsed_firmware_file_t parsed = {};
};

TEST_F(ParseFile, BinStartsAtZero) {
  ASSERT_EQ(parse(".bin", binary({1, 2, 3}), kBl808FlashMap), 0);
  EXPECT_EQ(parsed.file_address, 0u);
  EXPECT_EQ(parsed.payload_address, 0u);
  ASSERT_EQ(parsed.payload_length, 3u);
  EXPECT_EQ(parsed.payload[2], 3);
}

TEST_F(ParseFile, EmptyBinHasNoPayload) {
  ASSERT_EQ(parse(".bin", "", kBl808FlashMap), 0);
  EXPECT_EQ(parsed.payload_length, 0u);
}

TEST_F(ParseFile, StartOfFlashMapBecomesZero) {
  ASSERT_GE(parse_hex_at(kBl60xFlashMap, kBl60xFlashMap), 0);
  EXPECT_EQ(parsed.file_address, kBl60xFlashMap);
  EXPECT_EQ(parsed.payload_address, 0u);
}

TEST_F(ParseFile, AddressInFlashMapBecomesRelative) {
  ASSERT_GE(parse_hex_at(0x230FFC00, kBl60xFlashMap), 0);
  EXPECT_EQ(parsed.file_address, 0x230FFC00u);
  EXPECT_EQ(parsed.payload_address, 0xFFC00u);
}

TEST_F(ParseFile, AddressBelowFlashMapIsKept) {
  ASSERT_GE(parse_hex_at(kBl60xFlashMap - 1, kBl60xFlashMap), 0);
  EXPECT_EQ(parsed.payload_address, kBl60xFlashMap - 1);
}

TEST_F(ParseFile, UsesFlashMapOfChip) {
  ASSERT_GE(parse_hex_at(0x58000010, kBl808FlashMap), 0);
  EXPECT_EQ(parsed.file_address, 0x58000010u);
  EXPECT_EQ(parsed.payload_address, 0x10u);
}

TEST_F(ParseFile, Bl808HeaderSectionDoesNotWrap) {
  std::string contents = hex_section(0x57FFF000, {0xAA}) +
                         hex_section(kBl808FlashMap, {0xBB}) + hex_end();
  ASSERT_GE(parse(".hex", contents, kBl808FlashMap), 0);
  EXPECT_EQ(parsed.file_address, 0x57FFF000u);
  EXPECT_EQ(parsed.payload_address, 0x57FFF000u);
  ASSERT_EQ(parsed.payload_length, 0x1001u);
  EXPECT_EQ(parsed.payload[0], 0xAA);
  EXPECT_EQ(parsed.payload[1], 0x00);
  EXPECT_EQ(parsed.payload[0x1000], 0xBB);
}

TEST_F(ParseFile, RejectsUnknownExtension) {
  EXPECT_EQ(parse(".elf", "", kBl808FlashMap), PARSED_ERROR_INVALID_FILETYPE);
}

TEST_F(ParseFile, RejectsCorruptHex) {
  EXPECT_LT(parse(".hex", ":0100000001FF\n", kBl808FlashMap), 0);
}

TEST_F(ParseFile, DfuFileMetadataReachesFirmware) {
  std::ifstream input(SOURCE_DIR "/lib/tests/data/test.dfu", std::ios::binary);
  const std::string contents((std::istreambuf_iterator<char>(input)), {});
  ASSERT_EQ(parse(".dfu", contents, kBl60xFlashMap), 0);
  ASSERT_TRUE(parsed.has_dfu_suffix);
  expect_dfu_suffix(parsed.dfu_suffix);

  struct blisp_firmware* created = nullptr;
  flash_layout_result_t result;
  ASSERT_EQ(blisp_firmware_create(&blisp_chip_bl70x, &parsed, &result, &created),
            BLISP_OK);
  std::unique_ptr<struct blisp_firmware, decltype(&blisp_firmware_free)> firmware(
      created, blisp_firmware_free);
  EXPECT_EQ(parsed.payload, nullptr);
  const auto* suffix = blisp_firmware_get_dfu_suffix(firmware.get());
  ASSERT_NE(suffix, nullptr);
  expect_dfu_suffix(*suffix);
}

TEST_F(ParseFile, ClearsDfuMetadataForOtherFormatsAndFailures) {
  for (const std::string extension : {".bin", ".hex", ".elf", ".dfu"}) {
    SCOPED_TRACE(extension);
    parsed.has_dfu_suffix = true;
    parsed.dfu_suffix = kTestDfuSuffix;
    const std::string contents = extension == ".hex"
                                     ? hex_section(0, {1}) + hex_end()
                                     : "";
    const int result = parse(extension, contents, kBl60xFlashMap);
    if (extension == ".bin" || extension == ".hex") {
      EXPECT_EQ(result, 0);
    } else {
      EXPECT_LT(result, 0);
    }
    EXPECT_FALSE(parsed.has_dfu_suffix);
    expect_dfu_suffix(parsed.dfu_suffix, {});
    free(parsed.payload);
    parsed.payload = nullptr;
  }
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
