// SPDX-License-Identifier: MIT
#ifndef BLISP_TESTS_FIRMWARE_FILES_H
#define BLISP_TESTS_FIRMWARE_FILES_H

#include <gtest/gtest.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <string>
#include <vector>
#include "blisp_firmware.h"

// test.dfu suffix values, independently decoded with Python struct.unpack.
static const struct blisp_dfu_suffix kTestDfuSuffix = {
    0x0000, 0x162E, 0x1234, 0x011A, 0x21C09131};

inline void expect_dfu_suffix(
    const struct blisp_dfu_suffix& actual,
    const struct blisp_dfu_suffix& expected = kTestDfuSuffix) {
  EXPECT_EQ(actual.bcdDevice, expected.bcdDevice);
  EXPECT_EQ(actual.idProduct, expected.idProduct);
  EXPECT_EQ(actual.idVendor, expected.idVendor);
  EXPECT_EQ(actual.bcdDFU, expected.bcdDFU);
  EXPECT_EQ(actual.dwCRC, expected.dwCRC);
}

class TemporaryFile {
 public:
  TemporaryFile(const std::string& extension, const std::string& contents) {
    const auto* test = ::testing::UnitTest::GetInstance()->current_test_info();
    path_ = ::testing::TempDir() + "blisp_" + test->test_suite_name() + "_" +
            test->name() + extension;
    std::ofstream file(path_, std::ios::binary);
    file << contents;
  }
  ~TemporaryFile() { std::remove(path_.c_str()); }
  TemporaryFile(const TemporaryFile&) = delete;
  TemporaryFile& operator=(const TemporaryFile&) = delete;

  const std::string& path() const { return path_; }

 private:
  std::string path_;
};

inline std::string hex_record(uint8_t type,
                              uint16_t address,
                              const std::vector<uint8_t>& data) {
  std::vector<uint8_t> bytes = {static_cast<uint8_t>(data.size()),
                                static_cast<uint8_t>(address >> 8),
                                static_cast<uint8_t>(address), type};
  bytes.insert(bytes.end(), data.begin(), data.end());
  uint8_t sum = 0;
  for (uint8_t byte : bytes) {
    sum = static_cast<uint8_t>(sum + byte);
  }
  bytes.push_back(static_cast<uint8_t>(-sum));

  std::string record = ":";
  for (uint8_t byte : bytes) {
    char digits[3];
    std::snprintf(digits, sizeof(digits), "%02X", byte);
    record += digits;
  }
  return record + "\n";
}

// Omit the EOF record so tests can concatenate sections.
inline std::string hex_section(uint32_t address,
                               const std::vector<uint8_t>& data) {
  constexpr size_t kRecordSize = 16;
  std::string records;
  for (size_t i = 0; i < data.size(); i += kRecordSize) {
    uint32_t record_address = address + static_cast<uint32_t>(i);
    size_t end = std::min(i + kRecordSize, data.size());
    records += hex_record(0x04, 0,
                          {static_cast<uint8_t>(record_address >> 24),
                           static_cast<uint8_t>(record_address >> 16)});
    records += hex_record(0x00, static_cast<uint16_t>(record_address),
                          {data.begin() + i, data.begin() + end});
  }
  return records;
}

inline std::string hex_end() {
  return hex_record(0x01, 0, {});
}

inline std::string binary(const std::vector<uint8_t>& data) {
  return std::string(data.begin(), data.end());
}

#endif  // BLISP_TESTS_FIRMWARE_FILES_H
