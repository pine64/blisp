#ifndef PARSE_FILE_H_
#define PARSE_FILE_H_
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h> /* ssize_t */
#if defined(_MSC_VER)
#include <BaseTsd.h>
typedef SSIZE_T ssize_t;
#endif
#include "parsed_firmware_file.h"

#ifdef __cplusplus
extern "C" {
#endif

#define PARSED_ERROR_INVALID_FILETYPE -0x1000
#define PARSED_ERROR_CANT_OPEN_FILE -0x1001
#define PARSED_ERROR_TOO_BIG -0x1003 /* Input expands to be too big */
#define PARSED_ERROR_OUT_OF_MEMORY -0x1004
#define PARSED_ERROR_BAD_DFU -0x1002 /* DFU file provided but not valid */

// Parse one contiguous image, zero-filling gaps in HEX files. Preserve the
// original address and its offset from flash_map_address. Returns 0 on success
// or a negative error code.
int parse_firmware_file(const char* file_path_on_disk,
                        uint32_t flash_map_address,
                        parsed_firmware_file_t* parsed_results);

// Returns the byte count or a negative PARSED_ERROR_* code. The caller frees
// *file_contents, which is NULL on error or for an empty file. The bounded
// variant rejects sizes above max_bytes before allocating any payload memory.
ssize_t get_file_contents_bounded(const char* file_path_on_disk,
                                  uint8_t** file_contents,
                                  size_t max_bytes);
ssize_t get_file_contents(const char* file_path_on_disk,
                          uint8_t** file_contents);

#ifdef __cplusplus
}
#endif

#endif  // PARSE_FILE_H_
