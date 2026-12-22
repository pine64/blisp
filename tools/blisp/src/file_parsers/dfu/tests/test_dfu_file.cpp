//
// Created by ralim on 26/09/22.
//

#include <gtest/gtest.h>
#include "dfu_file.h"
#include "parse_file.h"
#include "../../../tests/firmware_files.h"
TEST(DFU_FILE_PARSER, ParseTestFile) {
  uint8_t* payload = nullptr;
  size_t payload_size = 0;
  size_t payload_address = 0;
  int res = dfu_file_parse(SOURCE_DIR
                           "/tools/blisp/src/file_parsers/dfu/tests/test.dfu",
                           &payload, &payload_size, &payload_address);
  ASSERT_EQ(res, 0);
  ASSERT_EQ(payload_size, 1337);
  ASSERT_EQ(payload_address, 0x11223344);
  free(payload);
}

TEST(DFU_FILE_PARSER, RejectsElementLongerThanTarget) {
  std::ifstream input(
      SOURCE_DIR "/tools/blisp/src/file_parsers/dfu/tests/test.dfu",
      std::ios::binary);
  std::string bytes((std::istreambuf_iterator<char>(input)), {});
  ASSERT_EQ(bytes.size(), 1646u);
  // UM0391: change the fixture's element length from 1337 to 1338.
  // Suffix CRC independently recomputed with Python zlib.crc32 ^ 0xffffffff.
  bytes[289] = 0x3a;
  bytes.replace(bytes.size() - 4, 4, "\xc5\x8c\x02\xe8", 4);
  TemporaryFile file(".dfu", bytes);
  uint8_t* payload = nullptr;
  size_t size = 0, address = 0;
  EXPECT_EQ(dfu_file_parse(file.path().c_str(), &payload, &size, &address),
            PARSED_ERROR_BAD_DFU);
  EXPECT_EQ(payload, nullptr);
}
