

#ifndef BLISP_DFU_FILE_H
#define BLISP_DFU_FILE_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "blisp_firmware.h"

#ifdef __cplusplus
extern "C" {
#endif
// Returns 0 and an owned payload on success, or a negative parser error.
// Optional `suffix` receives decoded fields on success and is zeroed on error.
int dfu_file_parse(const char* file_path_on_disk,
                   uint8_t** payload,
                   size_t* payload_length,
                   size_t* payload_address,
                   struct blisp_dfu_suffix* suffix);
// As above, for a file in memory. Errors are returned without being logged and
// include PARSED_ERROR_BAD_DFU_SUFFIX_LENGTH.
int blisp_dfu_parse_bytes(const uint8_t* data,
                          size_t size_bytes,
                          uint8_t** payload,
                          size_t* payload_length,
                          size_t* payload_address,
                          struct blisp_dfu_suffix* suffix);
#ifdef __cplusplus
};
#endif

#endif  // BLISP_DFU_FILE_H
