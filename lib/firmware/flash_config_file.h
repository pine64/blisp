// SPDX-License-Identifier: MIT
#ifndef BLISP_FLASH_CONFIG_FILE_H
#define BLISP_FLASH_CONFIG_FILE_H

#include <stddef.h>
#include <stdint.h>
#include "blisp_struct.h"
#include "error_codes.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Parse Flash Cube's [FLASH_CFG] section. Each key must appear once.
 * Values are decimal or 0x-prefixed hexadecimal; `#` starts a comment.
 *
 * Return BLISP_ERR_CANT_OPEN_FILE on open failure or BLISP_ERR_UNKNOWN on
 * read or parse failure. Only BLISP_OK updates `cfg`.
 */
blisp_return_t flash_config_file_parse(const char* file_path_on_disk,
                                       struct bl808_spi_flash_cfg_t* cfg);

/**
 * As above, for a non-NULL buffer, which needs no trailing newline or NUL.
 * `name` identifies it in messages. Return BLISP_ERR_INVALID_FILE on failure.
 */
blisp_return_t blisp_flash_config_parse_bytes(
    const char* name,
    const uint8_t* data,
    size_t size_bytes,
    struct bl808_spi_flash_cfg_t* cfg);

#ifdef __cplusplus
}
#endif

#endif  // BLISP_FLASH_CONFIG_FILE_H
