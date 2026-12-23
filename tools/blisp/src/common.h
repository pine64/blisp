// SPDX-License-Identifier: MIT
#ifndef BLISP_COMMON_H
#define BLISP_COMMON_H

#include <stdint.h>
#include <blisp.h>
#include <argtable3.h>

#define DEFAULT_BAUDRATE BLISP_DEFAULT_BAUDRATE

// https://gcc.gnu.org/onlinedocs/cpp/Stringizing.html
#define STR(x) #x
#define XSTR(x) STR(x)

/**
 * Connect to the ROM and load the flash loader if required. On BL808,
 * `flash_config_path` overrides the JEDEC table and `allow_default` permits
 * fallback settings for unlisted IDs. These options are mutually exclusive.
 */
blisp_return_t blisp_common_prepare_flash(struct blisp_device* device,
                                          const char* flash_config_path,
                                          bool allow_default);
void blisp_common_progress_callback(uint32_t current_value, uint32_t max_value);
blisp_return_t blisp_common_init_device(struct blisp_device* device, struct arg_str* port_name, struct arg_str* chip_type, uint32_t baudrate);

#endif  // BLISP_COMMON_H
