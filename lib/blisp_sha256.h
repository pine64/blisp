// SPDX-License-Identifier: MIT
// Library-internal streaming SHA-256, as specified by NIST FIPS 180-4.
#ifndef BLISP_SHA256_H
#define BLISP_SHA256_H

#include <stddef.h>
#include <stdint.h>
#include "blisp.h"

#define BLISP_SHA256_BLOCK_SIZE 64

struct blisp_sha256 {
  uint32_t state[8];
  uint64_t message_size;  // in bytes
  // Partial block; message_size % BLISP_SHA256_BLOCK_SIZE bytes are valid.
  uint8_t block[BLISP_SHA256_BLOCK_SIZE];
};

void blisp_sha256_init(struct blisp_sha256* sha);

/**
 * Append `size` bytes from `data` to the current message.
 */
void blisp_sha256_update(struct blisp_sha256* sha,
                         const uint8_t* data,
                         size_t size);

/**
 * Write the digest and finalise the context. Reinitialise before reuse.
 */
void blisp_sha256_finish(struct blisp_sha256* sha,
                         uint8_t digest[BLISP_SHA256_SIZE]);

/**
 * Compute SHA-256 over `size` bytes starting at `data`.
 */
void blisp_sha256_calculate(const uint8_t* data,
                            size_t size,
                            uint8_t digest[BLISP_SHA256_SIZE]);

#endif  // BLISP_SHA256_H
