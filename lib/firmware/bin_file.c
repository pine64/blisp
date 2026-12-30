#include "bin_file.h"
#include "parse_file.h"

int blisp_bin_parse_bytes(const uint8_t* data,
                          size_t size_bytes,
                          uint8_t** payload,
                          size_t* payload_length,
                          size_t* payload_address) {
  *payload = NULL;
  *payload_length = 0;
  *payload_address = 0;  // Raw binaries have no embedded address.
#if SIZE_MAX > UINT32_MAX
  // Flash addresses are 32-bit, so a larger image can never fit.
  if (size_bytes > UINT32_MAX) {
    return PARSED_ERROR_TOO_BIG;
  }
#endif
  if (size_bytes == 0) {
    return 0;
  }
  *payload = malloc(size_bytes);
  if (*payload == NULL) {
    return PARSED_ERROR_OUT_OF_MEMORY;
  }
  memcpy(*payload, data, size_bytes);
  *payload_length = size_bytes;
  return 0;
}

int bin_file_parse(const char* file_path_on_disk,
                   uint8_t** payload,
                   size_t* payload_length,
                   size_t* payload_address) {
  *payload = NULL;
  *payload_length = 0;
  *payload_address = 0;
  uint8_t* contents = NULL;
  // Bounded so that an oversized file is reported before it is read.
  ssize_t len =
      get_file_contents_bounded(file_path_on_disk, &contents, UINT32_MAX);
  if (len < 0) {
    return (int)len;
  }
  *payload = contents;
  *payload_length = (size_t)len;
  return 0;
}
