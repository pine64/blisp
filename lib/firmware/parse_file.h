#ifndef PARSE_FILE_H_
#define PARSE_FILE_H_
#include <stdio.h>
#include <stdlib.h>
#include <sys/types.h> /* ssize_t */
#if defined(_MSC_VER)
#include <BaseTsd.h>
typedef SSIZE_T ssize_t;
#endif
#include "blisp_firmware.h"
#include "error_codes.h"
#include "parsed_firmware_file.h"

#ifdef __cplusplus
extern "C" {
#endif

// Parse one contiguous image, zero-filling gaps in HEX files. Preserve the
// original address and its offset from flash_map_address. Returns 0 on success
// or a negative error code.
// The caller frees any previous payload before reusing parsed_results.
int parse_firmware_file(const char* file_path_on_disk,
                        uint32_t flash_map_address,
                        parsed_firmware_file_t* parsed_results);

// As parse_firmware_file, for an image in memory. Nothing is logged for a
// malformed image; the caller reports the returned code.
int blisp_parse_firmware_bytes(blisp_firmware_format_t format,
                               const uint8_t* data,
                               size_t size_bytes,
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

// Read an open stream to its end without seeking, so pipes work too. Returns 0
// and an owned, non-NULL buffer, or PARSED_ERROR_CANT_OPEN_FILE for a read
// error or PARSED_ERROR_OUT_OF_MEMORY. The caller reports errors.
int blisp_read_stream(FILE* file, uint8_t** contents, size_t* size_bytes);

#ifdef __cplusplus
}
#endif

#endif  // PARSE_FILE_H_
