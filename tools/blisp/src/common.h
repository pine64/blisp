// SPDX-License-Identifier: MIT
#ifndef BLISP_COMMON_H
#define BLISP_COMMON_H

#include <argtable3.h>
#include <blisp_session.h>
#include <stdint.h>

#define DEFAULT_BAUDRATE BLISP_DEFAULT_BAUDRATE

// https://gcc.gnu.org/onlinedocs/cpp/Stringizing.html
#define STR(x) #x
#define XSTR(x) STR(x)

/**
 * Open the port for the chip named by `chip_type`. Library messages go to the
 * console, as does the progress of loader uploads, reads and writes.
 */
blisp_return_t blisp_common_open_session(struct arg_str* port_name,
                                         struct arg_str* chip_type,
                                         uint32_t baudrate,
                                         const struct blisp_chip** chip,
                                         struct blisp_session** session);

/**
 * Prepare the chip with the --flash-config and --allow-default-flash-config
 * options, which are for BL808 and BL606P only and mutually exclusive.
 */
blisp_return_t blisp_common_prepare_session(struct blisp_session* session,
                                            const struct blisp_chip* chip,
                                            struct arg_file* flash_config,
                                            struct arg_lit* allow_default);

#endif  // BLISP_COMMON_H
