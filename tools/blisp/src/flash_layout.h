// SPDX-License-Identifier: MIT
#ifndef BLISP_FLASH_LAYOUT_H
#define BLISP_FLASH_LAYOUT_H

#include <blisp_chip.h>
#include <blisp_struct.h>
#include <stdint.h>
#include "parsed_firmware_file.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint32_t address;  // Offset into flash
  uint32_t length;   // In bytes, never 0
  uint32_t erase_end;  // Inclusive end address
} flash_region_t;

typedef enum {
  BOOT_HEADER_NONE,  // The image is written as it is
  BOOT_HEADER_BL60X_BL70X,
  BOOT_HEADER_BL808,
} boot_header_type_t;

typedef struct {
  boot_header_type_t generated_header;
  flash_region_t header;  // Only set when a header is generated
  flash_region_t payload;
} flash_layout_t;

typedef enum {
  FLASH_LAYOUT_OK = 0,
  FLASH_LAYOUT_EMPTY,
  FLASH_LAYOUT_OUT_OF_RANGE,
  FLASH_LAYOUT_HEADER_WITHOUT_CODE,
  FLASH_LAYOUT_HEADER_MISPLACED,
  FLASH_LAYOUT_HEADER_INVALID,
  FLASH_LAYOUT_HEADER_MISSING,
} flash_layout_result_t;

/**
 * Resolve flash offsets and select a boot header format if needed.
 * Use `layout` only when the result is FLASH_LAYOUT_OK.
 */
flash_layout_result_t plan_flash_layout(const struct blisp_chip* chip,
                                        const parsed_firmware_file_t* image,
                                        flash_layout_t* layout);

/** Why an image was refused, worded to follow "Cannot flash <file>: ". */
const char* describe_flash_layout_result(flash_layout_result_t result);

/** Fills `header` for an image with `code_length` bytes of code. */
void build_bl808_boot_header(struct bl808_bootheader_t* header,
                             uint32_t code_length);

#ifdef __cplusplus
}
#endif

#endif  // BLISP_FLASH_LAYOUT_H
