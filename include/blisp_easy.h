// SPDX-License-Identifier: MIT
#ifndef BLISP_BLISP_EASY_H
#define BLISP_BLISP_EASY_H

#include <stdio.h>
#include "blisp.h"
#include "blisp_callbacks.h"
#include "error_codes.h"

#ifdef __cplusplus
extern "C" {
#endif

struct blisp_easy_transport {
  uint8_t type;  // 0 - memory, 1 - FILE file_handle
  union {
    FILE* file_handle;
    struct {
      void* data_location;
      uint32_t data_size;
      uint32_t current_position;
    } memory;
  } data;
};

typedef void (*blisp_easy_progress_callback)(uint32_t current_value,
                                             uint32_t max_value);

struct blisp_easy_transport blisp_easy_transport_new_from_file(FILE* file);
struct blisp_easy_transport blisp_easy_transport_new_from_memory(
    void* data_location,
    uint32_t data_size);

int32_t blisp_easy_load_segment_data(
    struct blisp_device* device,
    uint32_t segment_size,
    struct blisp_easy_transport* segment_transport,
    blisp_easy_progress_callback progress_callback);

int32_t blisp_easy_load_ram_image(
    struct blisp_device* device,
    struct blisp_easy_transport* image_transport,
    blisp_easy_progress_callback progress_callback);

int32_t blisp_easy_load_ram_app(struct blisp_device* device,
                                struct blisp_easy_transport* app_transport,
                                blisp_easy_progress_callback progress_callback);

int32_t blisp_easy_flash_write(struct blisp_device* device,
                               struct blisp_easy_transport* data_transport,
                               uint32_t flash_location,
                               uint32_t data_size,
                               blisp_easy_progress_callback progress_callback);

/**
 * Erase all sectors intersecting the `data_size` bytes at `flash_location`,
 * then program `data`. Partial sectors lose bytes outside the requested range.
 *
 * Targets with XIP SHA-256 verify each block and retry mismatched sectors up
 * to four times with 4 KiB sectors and 256-byte pages. Other geometries get
 * one verified pass. Without XIP SHA-256, BLISP_OK reflects write status only.
 */
blisp_return_t blisp_easy_flash_program(
    struct blisp_device* device,
    const uint8_t* data,
    uint32_t flash_location,
    uint32_t data_size,
    blisp_easy_progress_callback progress_callback);

/**
 * Works the same as blisp_easy_read except output is sent via callback instead
 * of being written to a FILE.
 *
 * Passes `data_size` bytes from flash offset
 * `flash_location` to `on_data`, one call per block of up to 64 KiB in address
 * order. Retry failed blocks up to four times. If XIP SHA-256 is available,
 * verify each block before passing it on. The read reply itself has no
 * checksum.
 *
 * Returns BLISP_EASY_ERR_TRANSPORT_ERROR if `on_data` returns false.
 */
int32_t blisp_easy_flash_read_callback(
    struct blisp_device* device,
    uint32_t flash_location,
    uint32_t data_size,
    blisp_data_callback on_data,
    void* user_data,
    blisp_easy_progress_callback progress_callback);

/**
 * Copy `data_size` bytes from flash offset `flash_location` to `output`.
 * Retry failed blocks up to four times. If XIP SHA-256 is available, verify
 * each block before writing it. The read reply itself has no checksum.
 */
int32_t blisp_easy_flash_read(struct blisp_device* device,
                              FILE* output,
                              uint32_t flash_location,
                              uint32_t data_size,
                              blisp_easy_progress_callback progress_callback);

/**
 * Compare the SHA-256 of `data` with the digest of `data_size` bytes at
 * flash offset `flash_location`. Return BLISP_OK on a match,
 * BLISP_ERR_VERIFY_FAILED on mismatch or BLISP_ERR_NOT_IMPLEMENTED if the
 * target lacks XIP SHA-256 support.
 */
blisp_return_t blisp_easy_flash_verify(struct blisp_device* device,
                                       const uint8_t* data,
                                       uint32_t flash_location,
                                       uint32_t data_size);

#ifdef __cplusplus
}
#endif

#endif  // BLISP_BLISP_EASY_H
