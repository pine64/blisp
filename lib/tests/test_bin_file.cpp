// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <cstdlib>
#include <memory>
#include <string>
#include "bin_file.h"
#include "parse_file.h"

namespace {
struct BoundedRead {
  std::unique_ptr<uint8_t, decltype(&std::free)> contents{nullptr, &std::free};
  ssize_t result = 0;
  size_t max_bytes = 0;
  size_t calls = 0;
  std::string path;
};

BoundedRead bounded_read;
constexpr char kFilePath[] = "firmware.bin";
}  // namespace

// Resolve only the reader locally; bin_file.c comes from the static library.
extern "C" ssize_t get_file_contents_bounded(const char* path,
                                             uint8_t** contents,
                                             size_t max_bytes) {
  bounded_read.path = path;
  bounded_read.max_bytes = max_bytes;
  ++bounded_read.calls;
  *contents = bounded_read.contents.release();
  return bounded_read.result;
}

class BinFile : public ::testing::Test {
 protected:
  void SetUp() override { bounded_read = BoundedRead{}; }

  void TearDown() override {
    if (payload != &sentinel) {
      free(payload);
    }
  }

  int parse_file() {
    int result = bin_file_parse(kFilePath, &payload, &size_bytes, &address);
    EXPECT_EQ(bounded_read.calls, 1u);
    EXPECT_EQ(bounded_read.path, kFilePath);
    EXPECT_EQ(bounded_read.max_bytes, static_cast<size_t>(UINT32_MAX));
    return result;
  }

  void expect_empty_outputs() {
    EXPECT_EQ(payload, nullptr);
    EXPECT_EQ(size_bytes, 0u);
    EXPECT_EQ(address, 0u);
  }

  uint8_t sentinel = 0xFF;
  uint8_t* payload = &sentinel;
  size_t size_bytes = 123;
  size_t address = 456;
};

TEST_F(BinFile, TransfersReaderAllocationWithoutCopying) {
  constexpr size_t kSizeBytes = 4;
  bounded_read.contents.reset(static_cast<uint8_t*>(malloc(kSizeBytes)));
  ASSERT_NE(bounded_read.contents, nullptr);
  uint8_t* allocation = bounded_read.contents.get();
  const uint8_t expected[] = {0x00, 0x7F, 0x80, 0xFF};
  memcpy(allocation, expected, kSizeBytes);
  bounded_read.result = kSizeBytes;

  ASSERT_EQ(parse_file(), 0);
  EXPECT_EQ(payload, allocation);
  ASSERT_EQ(size_bytes, kSizeBytes);
  EXPECT_EQ(address, 0u);
  EXPECT_EQ(memcmp(payload, expected, kSizeBytes), 0);
}

TEST_F(BinFile, EmptyFileClearsOutputs) {
  ASSERT_EQ(parse_file(), 0);
  expect_empty_outputs();
}

class BinFileReadError : public BinFile,
                         public ::testing::WithParamInterface<int> {};

TEST_P(BinFileReadError, PropagatesErrorAndClearsOutputs) {
  bounded_read.result = GetParam();
  EXPECT_EQ(parse_file(), GetParam());
  expect_empty_outputs();
}

INSTANTIATE_TEST_SUITE_P(ReaderErrors,
                         BinFileReadError,
                         ::testing::Values(PARSED_ERROR_CANT_OPEN_FILE,
                                           PARSED_ERROR_OUT_OF_MEMORY,
                                           PARSED_ERROR_TOO_BIG));

TEST_F(BinFile, BytesApiCopiesInput) {
  uint8_t input[] = {0x00, 0x7F, 0x80, 0xFF};
  ASSERT_EQ(blisp_bin_parse_bytes(input, sizeof(input), &payload, &size_bytes,
                                  &address),
            0);
  EXPECT_NE(payload, input);
  ASSERT_EQ(size_bytes, sizeof(input));
  EXPECT_EQ(address, 0u);
  EXPECT_EQ(memcmp(payload, input, sizeof(input)), 0);
  input[0] = 0x12;
  EXPECT_EQ(payload[0], 0x00);
  payload[1] = 0x34;
  EXPECT_EQ(input[1], 0x7F);
  EXPECT_EQ(bounded_read.calls, 0u);
}

TEST_F(BinFile, EmptyBytesClearOutputs) {
  ASSERT_EQ(blisp_bin_parse_bytes(nullptr, 0, &payload, &size_bytes, &address),
            0);
  expect_empty_outputs();
}

#if SIZE_MAX > UINT32_MAX
TEST_F(BinFile, OversizedBytesRejectedBeforeAccessingInput) {
  const size_t oversized_bytes = static_cast<size_t>(UINT32_MAX) + 1;
  EXPECT_EQ(blisp_bin_parse_bytes(nullptr, oversized_bytes, &payload,
                                  &size_bytes, &address),
            PARSED_ERROR_TOO_BIG);
  expect_empty_outputs();
}
#endif
