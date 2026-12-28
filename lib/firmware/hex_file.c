#include "hex_file.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../blisp_context.h"
#include "parse_file.h"

// Convert ASCII hex character to integer
static int hex_to_int(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  return -1;
}

// Convert 2 ASCII hex characters to a byte
static int hex_byte_to_int(const char* str) {
  int high = hex_to_int(str[0]);
  int low = hex_to_int(str[1]);
  if (high < 0 || low < 0)
    return -1;
  return (high << 4) | low;
}

// Intel HEX permits a byte at UINT32_MAX, so the exclusive end needs 33 bits.
typedef struct {
  uint32_t start;
  uint64_t end;
  uint8_t* data;
} hex_image_t;

// Parse a single Intel HEX line into the record type and data
// Returns: Record Type on success, negative error code on failure
static int parse_hex_line(const char* line,
                          size_t len,
                          uint32_t* base_address,
                          hex_image_t* image) {
  // Line must start with ':' and have at least 11 characters (:BBAAAATTCC)
  if (len < 11 || line[0] != ':') {
    return HEX_PARSE_ERROR_INVALID_FORMAT;
  }

  // Extract record fields
  int byte_count = hex_byte_to_int(line + 1);
  if (byte_count < 0)
    return HEX_PARSE_ERROR_INVALID_FORMAT;

  // Make sure line is long enough
  if (len < (size_t)(11 + byte_count * 2)) {
    return HEX_PARSE_ERROR_INVALID_FORMAT;
  }

  int addr_high = hex_byte_to_int(line + 3);
  int addr_low = hex_byte_to_int(line + 5);
  if (addr_high < 0 || addr_low < 0)
    return HEX_PARSE_ERROR_INVALID_FORMAT;

  uint16_t record_address = (uint16_t)((addr_high << 8) | addr_low);

  int record_type = hex_byte_to_int(line + 7);
  if (record_type < 0)
    return HEX_PARSE_ERROR_INVALID_FORMAT;

  // Verify checksum
  uint8_t checksum = 0;
  for (int i = 1; i < 9 + byte_count * 2; i += 2) {
    int value = hex_byte_to_int(line + i);
    if (value < 0) {
      return HEX_PARSE_ERROR_INVALID_FORMAT;
    }
    checksum = (uint8_t)(checksum + value);
  }

  int file_checksum = hex_byte_to_int(line + 9 + byte_count * 2);
  if (file_checksum < 0) {
    return HEX_PARSE_ERROR_INVALID_FORMAT;
  }
  checksum = (uint8_t)(~checksum + 1);  // Two's complement
  // Verify checksum
  if (checksum != file_checksum) {
    return HEX_PARSE_ERROR_CHECKSUM;
  }

  // Process the record based on record type
  switch (record_type) {
    case HEX_RECORD_DATA: {
      if (byte_count == 0)
        break;
      uint64_t start = (uint64_t)*base_address + record_address;
      uint64_t end = start + byte_count;
      if (end > (uint64_t)UINT32_MAX + 1)
        return HEX_PARSE_ERROR_TOO_LARGE;

      if (!image->data) {
        if (start < image->start)
          image->start = (uint32_t)start;
        if (end > image->end)
          image->end = end;
        break;
      }

      // The sizing pass over the same bytes covered this range.
      size_t offset = (size_t)(start - image->start);
      for (int i = 0; i < byte_count; i++) {
        image->data[offset + i] = (uint8_t)hex_byte_to_int(line + 9 + i * 2);
      }
      break;
    }

    case HEX_RECORD_EOF:
      // End of file, nothing to do
      break;

    case HEX_RECORD_EXTENDED_SEGMENT:
    case HEX_RECORD_EXTENDED_LINEAR: {
      if (byte_count != 2)
        return HEX_PARSE_ERROR_INVALID_FORMAT;
      int value_high = hex_byte_to_int(line + 9);
      int value_low = hex_byte_to_int(line + 11);
      if (value_high < 0 || value_low < 0)
        return HEX_PARSE_ERROR_INVALID_FORMAT;
      uint32_t value = ((uint32_t)value_high << 8) | (uint32_t)value_low;
      int shift = record_type == HEX_RECORD_EXTENDED_LINEAR ? 16 : 4;
      *base_address = value << shift;
      break;
    }

    case HEX_RECORD_START_LINEAR:
      // Start linear address - store as a potential entry point
      // but not crucial for firmware extraction
      break;

    case HEX_RECORD_START_SEGMENT:
      // Start segment address - similar to above
      break;

    default:
      return HEX_PARSE_ERROR_UNSUPPORTED_RECORD;
  }

  return record_type;
}

static int parse_records(const uint8_t* data,
                         size_t size_bytes,
                         hex_image_t* image) {
  const char* line = (const char*)data;
  const char* data_end = line + size_bytes;
  uint32_t base_address = 0;
  while (line < data_end) {
    const char* newline = memchr(line, '\n', (size_t)(data_end - line));
    const char* line_end = newline ? newline : data_end;
    const char* next_line = newline ? newline + 1 : data_end;
    // A NUL ends the text of its line.
    const char* nul = memchr(line, '\0', (size_t)(line_end - line));
    if (nul)
      line_end = nul;
    while (line_end > line && line_end[-1] == '\r')
      line_end--;

    if (line_end > line && line[0] == ':') {
      int result =
          parse_hex_line(line, (size_t)(line_end - line), &base_address, image);
      if (result < 0)
        return result;
      if (result == HEX_RECORD_EOF)
        break;
    }
    line = next_line;
  }
  return 0;
}

int blisp_hex_parse_bytes(const uint8_t* data,
                          size_t size_bytes,
                          uint8_t** payload,
                          size_t* payload_length,
                          size_t* payload_address) {
  *payload = NULL;
  *payload_length = 0;
  *payload_address = 0;
  if (size_bytes == 0) {
    return HEX_PARSE_ERROR_INVALID_FORMAT;
  }

  hex_image_t image = {UINT32_MAX, 0, NULL};
  int result = parse_records(data, size_bytes, &image);
  if (result < 0 || image.end == 0) {
    return result < 0 ? result : HEX_PARSE_ERROR_INVALID_FORMAT;
  }

  const uint64_t max_payload_bytes = 128 * 1024 * 1024;
  uint64_t size = image.end - image.start;
  if (size > max_payload_bytes) {
    return HEX_PARSE_ERROR_TOO_LARGE;
  }
  image.data = calloc((size_t)size, sizeof(uint8_t));
  if (!image.data) {
    return HEX_PARSE_ERROR_OUT_OF_MEMORY;
  }

  result = parse_records(data, size_bytes, &image);
  if (result < 0) {
    free(image.data);
    return result;
  }
  *payload = image.data;
  *payload_length = (size_t)size;
  *payload_address = image.start;

  return 0;
}

int hex_file_parse(const char* file_path_on_disk,
                   uint8_t** payload,
                   size_t* payload_length,
                   size_t* payload_address) {
  *payload = NULL;
  FILE* file = fopen(file_path_on_disk, "r");
  if (!file) {
    blisp_log(BLISP_LOG_ERROR, "Could not open file %s for reading",
              file_path_on_disk);
    return PARSED_ERROR_CANT_OPEN_FILE;
  }

  uint8_t* contents = NULL;
  size_t size_bytes = 0;
  int result = blisp_read_stream(file, &contents, &size_bytes);
  fclose(file);
  if (result < 0) {
    return result == PARSED_ERROR_OUT_OF_MEMORY
               ? HEX_PARSE_ERROR_OUT_OF_MEMORY
               : HEX_PARSE_ERROR_INVALID_FORMAT;
  }
  result = blisp_hex_parse_bytes(contents, size_bytes, payload, payload_length,
                                 payload_address);
  free(contents);
  return result;
}
