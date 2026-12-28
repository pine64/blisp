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
 * Read a config file into an owned, non-NULL buffer. Failures are logged.
 * Returns BLISP_ERR_CANT_OPEN_FILE if it cannot be opened, or
 * BLISP_ERR_UNKNOWN if it cannot be read.
 */
blisp_return_t blisp_read_flash_config_file(const char* path,
                                            uint8_t** contents,
                                            size_t* size_bytes);

/**
 * Parse Flash Cube's [FLASH_CFG] section. Each key must appear once.
 * Values are decimal or 0x-prefixed hexadecimal; `#` starts a comment.
 *
 * `data` is not NULL and needs no trailing newline or NUL. `name` identifies
 * it in messages. Returns BLISP_ERR_INVALID_FILE on failure. Only BLISP_OK
 * updates `cfg`.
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
