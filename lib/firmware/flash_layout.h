// SPDX-License-Identifier: MIT
#ifndef BLISP_FLASH_LAYOUT_H
#define BLISP_FLASH_LAYOUT_H

#include <blisp_chip.h>
#include <blisp_struct.h>
#include <stdint.h>
#include "error_codes.h"
#include "parsed_firmware_file.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
  uint32_t address;  // Offset into flash
  uint32_t length;   // In bytes, never 0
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

/**
 * Resolve flash offsets and select a boot header format if needed.
 * Use `layout` only when the result is FLASH_LAYOUT_OK.
 */
flash_layout_result_t plan_flash_layout(const struct blisp_chip* chip,
                                        const parsed_firmware_file_t* image,
                                        flash_layout_t* layout);

/** Why an image was refused, worded to follow "Cannot flash <file>: ". */
const char* describe_flash_layout_result(flash_layout_result_t result);

/** Fills `header` for a BL808 or BL606P image with `code_length` code bytes. */
void build_bl808_boot_header(struct bl808_bootheader_t* header,
                             enum blisp_chip_type chip,
                             uint32_t code_length);

/** Sets the fields of a zeroed BL60x or BL70x `boot_header`. */
void fill_up_boot_header(struct bfl_boot_header* boot_header);

#ifdef __cplusplus
}
#endif

#endif  // BLISP_FLASH_LAYOUT_H
