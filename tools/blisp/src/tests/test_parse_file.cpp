// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <cstdlib>
#include "firmware_files.h"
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
