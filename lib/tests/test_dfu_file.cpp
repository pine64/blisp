

#include <gtest/gtest.h>
#include "dfu_file.h"
#include "firmware_files.h"
#include "parse_file.h"
TEST(DFU_FILE_PARSER, ParseTestFile) {
  uint8_t* payload = nullptr;
  size_t payload_size = 0;
  size_t payload_address = 0;
  int res = dfu_file_parse(SOURCE_DIR "/lib/tests/data/test.dfu", &payload,
                           &payload_size, &payload_address, nullptr);
  ASSERT_EQ(res, 0);
  ASSERT_EQ(payload_size, 1337);
  ASSERT_EQ(payload_address, 0x11223344);
  free(payload);
}

TEST(DFU_FILE_PARSER, RejectsElementLongerThanTarget) {
  std::ifstream input(SOURCE_DIR "/lib/tests/data/test.dfu", std::ios::binary);
  std::string bytes((std::istreambuf_iterator<char>(input)), {});
  ASSERT_EQ(bytes.size(), 1646u);
  // UM0391: change the fixture's element length from 1337 to 1338.
  // Suffix CRC independently recomputed with Python zlib.crc32 ^ 0xffffffff.
  bytes[289] = 0x3a;
  bytes.replace(bytes.size() - 4, 4, "\xc5\x8c\x02\xe8", 4);
  TemporaryFile file(".dfu", bytes);
  uint8_t* payload = nullptr;
  size_t size = 0, address = 0;
  struct blisp_dfu_suffix suffix = kTestDfuSuffix;
  EXPECT_EQ(
      dfu_file_parse(file.path().c_str(), &payload, &size, &address, &suffix),
      PARSED_ERROR_BAD_DFU);
  EXPECT_EQ(payload, nullptr);
  expect_dfu_suffix(suffix, {});
}

// The suffixes' CRCs were computed with Python zlib.crc32 ^ 0xffffffff.
class DfuMessages : public ::testing::Test {
 protected:
  void parse(const std::string& bytes) {
    TemporaryFile file(".dfu", bytes);
    path = file.path();
    uint8_t* payload = nullptr;
    size_t size = 0, address = 0;
    ::testing::internal::CaptureStdout();
    ::testing::internal::CaptureStderr();
    struct blisp_dfu_suffix suffix = kTestDfuSuffix;
    int res = dfu_file_parse(path.c_str(), &payload, &size, &address, &suffix);
    output = ::testing::internal::GetCapturedStdout();
    error = ::testing::internal::GetCapturedStderr();
    EXPECT_EQ(res, PARSED_ERROR_BAD_DFU);
    EXPECT_EQ(payload, nullptr);
    expect_dfu_suffix(suffix, {});
  }

  std::string path, output, error;
};

TEST_F(DfuMessages, SuffixLengthShorterThanASuffix) {
  parse(std::string("xxxxxxxx\1\0\2\0\3\0\x1a\1UFD\x05\x95\x35\xe9\x31", 24));
  EXPECT_EQ(error,
            "Unsupported DFU suffix length 5"
            "Invalid or unsupported DFU firmware in " +
                path + "\n");
}

TEST_F(DfuMessages, SuffixLengthLongerThanTheFile) {
  parse(std::string("xxxxxxxx\1\0\2\0\3\0\x1a\1UFD\xff\x97\x2e\x81\x6c", 24));
  EXPECT_EQ(error,
            "Invalid DFU suffix length 255"
            "Invalid or unsupported DFU firmware in " +
                path + "\n");
}

TEST_F(DfuMessages, DescribesStellarisPrefix) {
  // Address 0x2010 KiB and payload length 4
  parse(
      std::string("\1\0\x10\x20\4\0\0\0"
                  "abcd"
                  "\1\0\2\0\3\0\x1a\1UFD\x10\x1d\x21\x3a\x61",
                  28));
  EXPECT_EQ(output,
            "Possible TI Stellaris DFU prefix with the following properties\n"
            "Address:        0x00804000\n"
            "Payload length: 4\n");
  EXPECT_EQ(error, "Invalid or unsupported DFU firmware in " + path + "\n");
}

TEST_F(DfuMessages, DescribesLpcPrefix) {
  // Payload length 0x1234 in units of 512 bytes
  parse(
      std::string("\x1a\x3f\x34\x12\0\0\0\0\0\0\0\0\0\0\0\0"
                  "abcd"
                  "\1\0\2\0\3\0\x1a\1UFD\x10\x7a\xb2\x84\x7a",
                  36));
  EXPECT_EQ(output,
            "Possible unencrypted NXP LPC DFU prefix with the following "
            "properties\n"
            "Payload length: 2330 kiByte\n");
}

TEST(DFU_FILE_PARSER, RejectsBadCrcWithoutPublishingSuffix) {
  std::ifstream input(SOURCE_DIR "/lib/tests/data/test.dfu", std::ios::binary);
  std::string bytes((std::istreambuf_iterator<char>(input)), {});
  ASSERT_EQ(bytes.size(), 1646u);
  bytes[293] ^= 1;  // Corrupt the first payload byte without updating its CRC.
  uint8_t* payload = nullptr;
  size_t size = 0, address = 0;
  struct blisp_dfu_suffix suffix = kTestDfuSuffix;
  EXPECT_EQ(
      blisp_dfu_parse_bytes(reinterpret_cast<const uint8_t*>(bytes.data()),
                            bytes.size(), &payload, &size, &address, &suffix),
      PARSED_ERROR_BAD_DFU);
  EXPECT_EQ(payload, nullptr);
  expect_dfu_suffix(suffix, {});
}
