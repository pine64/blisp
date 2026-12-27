// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <string>
#include <vector>

extern "C" {
#include "blisp_sha256.h"
}

struct Vector {
  std::string message;
  const char* digest;
};

static std::string finish_hex(struct blisp_sha256& sha) {
  uint8_t digest[BLISP_SHA256_SIZE];
  blisp_sha256_finish(&sha, digest);
  std::string hex;
  for (uint8_t byte : digest) {
    char byte_hex[3];
    snprintf(byte_hex, sizeof(byte_hex), "%02x", byte);
    hex += byte_hex;
  }
  return hex;
}

static std::string hash(const std::string& message, size_t chunk_size) {
  struct blisp_sha256 sha;
  blisp_sha256_init(&sha);
  const uint8_t* data = reinterpret_cast<const uint8_t*>(message.data());
  for (size_t offset = 0; offset < message.size(); offset += chunk_size) {
    blisp_sha256_update(&sha, data + offset,
                        std::min(chunk_size, message.size() - offset));
  }
  return finish_hex(sha);
}

// NIST CAVP SHA256ShortMsg.rsp (Len = 0 and 8) and FIPS 180-4 examples.
static const std::vector<Vector> kNistVectors = {
    {"", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"},
    {"\xd3",
     "28969cdfa74a12c82f3bad960b0b000aca2ac329deea5c2328ebc6f2ba9802c1"},
    {"abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"},
    {"abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
     "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1"},
    {std::string(1000000, 'a'),
     "cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"}};

// At 56 bytes the padding needs a second block. Reference digests:
//   head -c <size> /dev/zero | tr '\0' a | sha256sum
static const std::vector<Vector> kPaddingVectors = {
    {std::string(55, 'a'),
     "9f4390f8d30c2dd92ec9f095b65e2b9ae9b0a925a5258e241c9f1e910f734318"},
    {std::string(56, 'a'),
     "b35439a4ac6f0948b6d6f9e3c6af0f5f590ce20f1bde7090ef7970686ec6738a"},
    {std::string(63, 'a'),
     "7d3e74a05d7db15bce4ad9ec0658ea98e3f06eeecf16b4c6fff2da457ddc2f34"},
    {std::string(64, 'a'),
     "ffe054fe7ae0cb6dc65c3af9b61d5209f439851db43d0ba5997337df154668eb"},
    {std::string(65, 'a'),
     "635361c48bb9eab14198e76ea8ab7f1a41685d6ad62aa9146d301d4f17eb0ae0"},
    {std::string(119, 'a'),
     "31eba51c313a5c08226adf18d4a359cfdfd8d2e816b13f4af952f7ea6584dcfb"},
    {std::string(120, 'a'),
     "2f3d335432c70b580af0e8e1b3674a7c020d683aa5f73aaaedfdc55af904c21c"}};

TEST(Sha256, MatchesNistVectors) {
  for (const Vector& vector : kNistVectors) {
    SCOPED_TRACE(vector.message.size());
    EXPECT_EQ(hash(vector.message, SIZE_MAX), vector.digest);
  }
}

TEST(Sha256, PadsMessagesAroundBlockBoundaries) {
  for (const Vector& vector : kPaddingVectors) {
    SCOPED_TRACE(vector.message.size());
    EXPECT_EQ(hash(vector.message, SIZE_MAX), vector.digest);
  }
}

TEST(Sha256, DigestDoesNotDependOnChunkSize) {
  for (size_t chunk_size : {1, 3, 55, 56, 63, 64, 65, 127, 128, 129}) {
    SCOPED_TRACE(chunk_size);
    for (const std::vector<Vector>& vectors : {kNistVectors, kPaddingVectors}) {
      for (const Vector& vector : vectors) {
        SCOPED_TRACE(vector.message.size());
        EXPECT_EQ(hash(vector.message, chunk_size), vector.digest);
      }
    }
  }
}

TEST(Sha256, DigestDoesNotDependOnFirstSplit) {
  const std::string& message = kNistVectors[3].message;
  std::string repeated;
  for (int i = 0; i < 4; i++) {
    repeated += message;
  }
  const uint8_t* data = reinterpret_cast<const uint8_t*>(repeated.data());
  // Reference: sha256sum of four copies of the 56-byte NIST message.
  const char* expected =
      "c7f1c8a20673c7b63215be59416f712f9e4a3dbd1f43f69db1ee27a1633d355c";
  for (size_t split = 0; split <= repeated.size(); split++) {
    SCOPED_TRACE(split);
    struct blisp_sha256 sha;
    blisp_sha256_init(&sha);
    blisp_sha256_update(&sha, data, split);
    blisp_sha256_update(&sha, data + split, repeated.size() - split);
    EXPECT_EQ(finish_hex(sha), expected);
  }
}
