#include "bin_file.h"
#include "parse_file.h"

int bin_file_parse(const char* file_path_on_disk,
                   uint8_t** payload,
                   size_t* payload_length,
                   size_t* payload_address) {
  *payload_address = 0;  // Raw binaries have no embedded address.
  *payload_length = 0;
  // Flash addresses are 32-bit, so a larger image can never fit.
  ssize_t len =
      get_file_contents_bounded(file_path_on_disk, payload, UINT32_MAX);
  if (len < 0) {
    return (int)len;
  }
  *payload_length = (size_t)len;
  return 0;
}
