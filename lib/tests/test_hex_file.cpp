// Intel hex file parser test

#include <gtest/gtest.h>
#include "firmware_files.h"
#include "hex_file.h"
#include "parse_file.h"

TEST(HEX_FILE_PARSER, ParseTestFile) {
  uint8_t* payload = nullptr;
  size_t payload_size = 0;
  size_t payload_address = 0;
  int res = hex_file_parse(SOURCE_DIR
                           "/lib/tests/data/test.hex",
                           &payload, &payload_size, &payload_address);
  // Shall return 0 on success
  ASSERT_EQ(res, 0);
  // The expected base address is 0x230F0000 + 0xFC00 = 0x230FFC00
  ASSERT_EQ(payload_address, 0x230FFC00u);
  // There are 7 data records of 16 bytes each, so payload size should be 0x70
  // (112 bytes)
  ASSERT_EQ(payload_size, 0x70u);

  // Optionally, check the first few bytes for expected values
  ASSERT_EQ(payload[0], 0x40);
  ASSERT_EQ(payload[1], 0x01);
  ASSERT_EQ(payload[2], 0x96);
  ASSERT_EQ(payload[3], 0x00);

  // Clean up
  free(payload);
}

TEST(HEX_FILE_PARSER, ParseNonExistentFile) {
  uint8_t* payload = nullptr;
  size_t payload_size = 0;
  size_t payload_address = 0;
  int res = hex_file_parse(SOURCE_DIR "/non_existent_file.hex", &payload,
                           &payload_size, &payload_address);

  ASSERT_EQ(res, PARSED_ERROR_CANT_OPEN_FILE);
}

class HexRecords : public ::testing::Test {
 protected:
  int parse(const std::string& records) {
    TemporaryFile file(".hex", records + hex_end());
    return hex_file_parse(file.path().c_str(), &payload, &size, &address);
  }

  void TearDown() override { free(payload); }

  uint8_t* payload = nullptr;
  size_t size = 0;
  size_t address = 0;
};

TEST_F(HexRecords, ParseInvalidFormat) {
  EXPECT_EQ(parse(":02000004FFFF\n"), HEX_PARSE_ERROR_INVALID_FORMAT);
  EXPECT_EQ(parse(hex_record(HEX_RECORD_DATA, 0, {})),
            HEX_PARSE_ERROR_INVALID_FORMAT);
}

TEST_F(HexRecords, LastByteOfAddressSpaceIsValid) {
  ASSERT_EQ(parse(hex_section(UINT32_MAX, {0xAB})), 0);
  EXPECT_EQ(address, UINT32_MAX);
  ASSERT_EQ(size, 1u);
  EXPECT_EQ(payload[0], 0xAB);
}

TEST_F(HexRecords, RejectsRecordWrappingPastLastByte) {
  EXPECT_EQ(
      parse(hex_section(0xFFFF0000, {1}) + hex_section(UINT32_MAX, {2, 3})),
      HEX_PARSE_ERROR_TOO_LARGE);
  EXPECT_EQ(payload, nullptr);
}

TEST_F(HexRecords, RejectsFullAddressSpaceBeforeNarrowing) {
  EXPECT_EQ(parse(hex_section(0, {1}) + hex_section(UINT32_MAX, {2})),
            HEX_PARSE_ERROR_TOO_LARGE);
  EXPECT_EQ(payload, nullptr);
}

TEST_F(HexRecords, HandlesOutOfOrderRecordsAndGaps) {
  ASSERT_EQ(parse(hex_section(0x80000002, {3}) + hex_section(0x80000000, {1})),
            0);
  EXPECT_EQ(address, 0x80000000u);
  ASSERT_EQ(size, 3u);
  EXPECT_EQ(payload[0], 1);
  EXPECT_EQ(payload[1], 0);
  EXPECT_EQ(payload[2], 3);
}

TEST_F(HexRecords, HandlesMaximumRecordAtSegmentBase) {
  std::vector<uint8_t> data(UINT8_MAX, 0xAB);
  ASSERT_EQ(parse(hex_record(HEX_RECORD_EXTENDED_SEGMENT, 0, {0xFF, 0xFF}) +
                  hex_record(HEX_RECORD_DATA, 1, data)),
            0);
  EXPECT_EQ(address, 0xFFFF1u);
  ASSERT_EQ(size, data.size());
  EXPECT_TRUE(std::equal(data.begin(), data.end(), payload));
}

TEST_F(HexRecords, ReadsFilesLargerThanTheInitialBuffer) {
  std::vector<uint8_t> data(20000);
  for (size_t i = 0; i < data.size(); i++) {
    data[i] = static_cast<uint8_t>(i * 7);
  }
  ASSERT_EQ(parse(hex_section(0x23000000, data)), 0);
  ASSERT_EQ(size, data.size());
  EXPECT_TRUE(std::equal(data.begin(), data.end(), payload));
}
