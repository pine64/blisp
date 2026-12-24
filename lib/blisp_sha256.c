// SPDX-License-Identifier: MIT
// Section references follow NIST FIPS 180-4.
#include "blisp_sha256.h"
#include <string.h>

#define ROUND_COUNT 64
#define STATE_WORD_COUNT 8
#define BLOCK_WORD_COUNT 16
// The message size in bits takes up the last 8 bytes of the padding.
#define MESSAGE_SIZE_OFFSET (BLISP_SHA256_BLOCK_SIZE - 8)
#define PADDING_START 0x80

// Section 5.3.3
static const uint32_t initial_state[STATE_WORD_COUNT] = {
    0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
    0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};

// Section 4.2.2
static const uint32_t K[ROUND_COUNT] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1,
    0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
    0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147,
    0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b,
    0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
    0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};

static uint32_t read_u32_be(const uint8_t* bytes) {
  return (uint32_t)bytes[0] << 24 | (uint32_t)bytes[1] << 16 |
         (uint32_t)bytes[2] << 8 | (uint32_t)bytes[3];
}

static void write_u32_be(uint8_t* bytes, uint32_t value) {
  bytes[0] = (uint8_t)(value >> 24);
  bytes[1] = (uint8_t)(value >> 16);
  bytes[2] = (uint8_t)(value >> 8);
  bytes[3] = (uint8_t)value;
}

static uint32_t rotr(uint32_t x, unsigned int n) {
  return x >> n | x << (32 - n);
}

// Section 6.2.2
static void process_block(uint32_t state[STATE_WORD_COUNT],
                          const uint8_t block[BLISP_SHA256_BLOCK_SIZE]) {
  uint32_t W[ROUND_COUNT];
  for (size_t t = 0; t < BLOCK_WORD_COUNT; t++) {
    W[t] = read_u32_be(&block[t * 4]);
  }
  for (size_t t = BLOCK_WORD_COUNT; t < ROUND_COUNT; t++) {
    uint32_t x = W[t - 15];
    uint32_t y = W[t - 2];
    uint32_t sigma0 = rotr(x, 7) ^ rotr(x, 18) ^ x >> 3;
    uint32_t sigma1 = rotr(y, 17) ^ rotr(y, 19) ^ y >> 10;
    W[t] = sigma1 + W[t - 7] + sigma0 + W[t - 16];
  }

  uint32_t a = state[0], b = state[1], c = state[2], d = state[3];
  uint32_t e = state[4], f = state[5], g = state[6], h = state[7];
  for (size_t t = 0; t < ROUND_COUNT; t++) {
    uint32_t sum1 = rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25);
    uint32_t ch = (e & f) ^ (~e & g);
    uint32_t T1 = h + sum1 + ch + K[t] + W[t];
    uint32_t sum0 = rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22);
    uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
    uint32_t T2 = sum0 + maj;
    h = g;
    g = f;
    f = e;
    e = d + T1;
    d = c;
    c = b;
    b = a;
    a = T1 + T2;
  }

  state[0] += a;
  state[1] += b;
  state[2] += c;
  state[3] += d;
  state[4] += e;
  state[5] += f;
  state[6] += g;
  state[7] += h;
}

static size_t get_buffered_size(const struct blisp_sha256* sha) {
  return (size_t)(sha->message_size % BLISP_SHA256_BLOCK_SIZE);
}

void blisp_sha256_init(struct blisp_sha256* sha) {
  memcpy(sha->state, initial_state, sizeof(sha->state));
  sha->message_size = 0;
}

void blisp_sha256_update(struct blisp_sha256* sha,
                         const uint8_t* data,
                         size_t size) {
  while (size > 0) {
    size_t buffered_size = get_buffered_size(sha);
    size_t chunk_size = BLISP_SHA256_BLOCK_SIZE - buffered_size;
    if (chunk_size > size) {
      chunk_size = size;
    }
    memcpy(&sha->block[buffered_size], data, chunk_size);
    sha->message_size += chunk_size;
    data += chunk_size;
    size -= chunk_size;
    if (get_buffered_size(sha) == 0) {
      process_block(sha->state, sha->block);
    }
  }
}

void blisp_sha256_finish(struct blisp_sha256* sha,
                         uint8_t digest[BLISP_SHA256_SIZE]) {
  // Padding, section 5.1.1
  size_t used = get_buffered_size(sha);
  sha->block[used++] = PADDING_START;
  if (used > MESSAGE_SIZE_OFFSET) {
    memset(&sha->block[used], 0, BLISP_SHA256_BLOCK_SIZE - used);
    process_block(sha->state, sha->block);
    used = 0;
  }
  memset(&sha->block[used], 0, MESSAGE_SIZE_OFFSET - used);
  uint64_t message_size_bits = sha->message_size * 8;
  write_u32_be(&sha->block[MESSAGE_SIZE_OFFSET],
               (uint32_t)(message_size_bits >> 32));
  write_u32_be(&sha->block[MESSAGE_SIZE_OFFSET + 4],
               (uint32_t)message_size_bits);
  process_block(sha->state, sha->block);

  for (size_t i = 0; i < STATE_WORD_COUNT; i++) {
    write_u32_be(&digest[i * 4], sha->state[i]);
  }
}

void blisp_sha256_calculate(const uint8_t* data,
                            size_t size,
                            uint8_t digest[BLISP_SHA256_SIZE]) {
  struct blisp_sha256 sha;
  blisp_sha256_init(&sha);
  blisp_sha256_update(&sha, data, size);
  blisp_sha256_finish(&sha, digest);
}
