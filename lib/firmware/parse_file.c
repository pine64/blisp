#include "parse_file.h"
#include <string.h>
#include "../blisp_context.h"
#include "bin_file.h"
#include "dfu_file.h"
#include "hex_file.h"

static const char* get_filename_ext(const char* filename) {
  const char* dot = strrchr(filename, '.');
  if (!dot || dot == filename)
    return "";
  return dot + 1;
}

// Normalise address, some builds will base the firmware at flash start but
// for the flasher we use 0 base (i.e. offsets into flash)
static void normalise_address(uint32_t flash_map_address,
                              parsed_firmware_file_t* parsed_results) {
  parsed_results->file_address = parsed_results->payload_address;
  if (parsed_results->payload_address >= flash_map_address) {
    parsed_results->payload_address -= flash_map_address;
  }
}

int parse_firmware_file(const char* file_path_on_disk,
                        uint32_t flash_map_address,
                        parsed_firmware_file_t* parsed_results) {
  memset(parsed_results, 0, sizeof(*parsed_results));
  // Switchcase on the extension of the file
  const char* ext = get_filename_ext(file_path_on_disk);
  int res = PARSED_ERROR_INVALID_FILETYPE;
  if (strncmp(ext, "dfu", 3) == 0 || strncmp(ext, "DFU", 3) == 0) {
    blisp_log(BLISP_LOG_INFO, "Input file identified as a .dfu file");
    // Handle as a .dfu file
    res = dfu_file_parse(file_path_on_disk, &parsed_results->payload,
                         &parsed_results->payload_length,
                         &parsed_results->payload_address,
                         &parsed_results->dfu_suffix);
    parsed_results->has_dfu_suffix = res == 0;
  } else if (strncmp(ext, "bin", 3) == 0 || strncmp(ext, "BIN", 3) == 0) {
    blisp_log(BLISP_LOG_INFO, "Input file identified as a .bin file");
    // Raw binary file
    res = bin_file_parse(file_path_on_disk, &parsed_results->payload,
                         &parsed_results->payload_length,
                         &parsed_results->payload_address);
  } else if (strncmp(ext, "hex", 3) == 0 || strncmp(ext, "HEX", 3) == 0) {
    blisp_log(BLISP_LOG_INFO, "Input file identified as a .hex file");
    // Intel HEX file
    res = hex_file_parse(file_path_on_disk, &parsed_results->payload,
                         &parsed_results->payload_length,
                         &parsed_results->payload_address);
  }

  normalise_address(flash_map_address, parsed_results);
  return res;
}

int blisp_parse_firmware_bytes(blisp_firmware_format_t format,
                               const uint8_t* data,
                               size_t size_bytes,
                               uint32_t flash_map_address,
                               parsed_firmware_file_t* parsed_results) {
  memset(parsed_results, 0, sizeof(*parsed_results));
  int res;
  switch (format) {
    case BLISP_FIRMWARE_BIN:
      res = blisp_bin_parse_bytes(
          data, size_bytes, &parsed_results->payload,
          &parsed_results->payload_length, &parsed_results->payload_address);
      break;
    case BLISP_FIRMWARE_HEX:
      res = blisp_hex_parse_bytes(
          data, size_bytes, &parsed_results->payload,
          &parsed_results->payload_length, &parsed_results->payload_address);
      break;
    case BLISP_FIRMWARE_DFU:
      res = blisp_dfu_parse_bytes(
          data, size_bytes, &parsed_results->payload,
          &parsed_results->payload_length, &parsed_results->payload_address,
          &parsed_results->dfu_suffix);
      parsed_results->has_dfu_suffix = res == 0;
      break;
    default:
      return PARSED_ERROR_INVALID_FILETYPE;
  }
  normalise_address(flash_map_address, parsed_results);
  return res;
}
