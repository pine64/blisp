#include "hex_file.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
                          uint32_t* base_address,
                          hex_image_t* image) {
  size_t len = strlen(line);

  // Line must start with ':' and have at least 11 characters (:BBAAAATTCC)
  if (line[0] != ':' || len < 11) {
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

  uint16_t record_address = (addr_high << 8) | addr_low;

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
    checksum += value;
  }

  int file_checksum = hex_byte_to_int(line + 9 + byte_count * 2);
  if (file_checksum < 0) {
    return HEX_PARSE_ERROR_INVALID_FORMAT;
  }
  checksum = ~checksum + 1;  // Two's complement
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

      // The file may have changed since the sizing pass.
      if (start < image->start || end > image->end)
        return HEX_PARSE_ERROR_TOO_LARGE;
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

static int parse_records(FILE* file, hex_image_t* image) {
  // Fixed fields, up to 255 encoded bytes, CRLF and terminator.
  char line[11 + 2 * UINT8_MAX + 3];
  uint32_t base_address = 0;
  while (fgets(line, sizeof(line), file)) {
    size_t len = strlen(line);
    // Trim trailing newline and carriage return
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
      line[--len] = 0;
    }
    if (len == 0 || line[0] != ':')
      continue;

    int result = parse_hex_line(line, &base_address, image);
    if (result < 0)
      return result;
    if (result == HEX_RECORD_EOF)
      break;
  }
  return ferror(file) ? HEX_PARSE_ERROR_INVALID_FORMAT : 0;
}

int hex_file_parse(const char* file_path_on_disk,
                   uint8_t** payload,
                   size_t* payload_length,
                   size_t* payload_address) {
  *payload = NULL;
  FILE* file = fopen(file_path_on_disk, "r");
  if (!file) {
    fprintf(stderr, "Could not open file %s for reading\n", file_path_on_disk);
    return PARSED_ERROR_CANT_OPEN_FILE;
  }

  hex_image_t image = {UINT32_MAX, 0, NULL};
  int result = parse_records(file, &image);
  if (result < 0 || image.end == 0 || fseek(file, 0, SEEK_SET) != 0) {
    fclose(file);
    return result < 0 ? result : HEX_PARSE_ERROR_INVALID_FORMAT;
  }

  const uint64_t max_payload_bytes = 128 * 1024 * 1024;
  uint64_t size = image.end - image.start;
  if (size > max_payload_bytes || size > SIZE_MAX) {
    fclose(file);
    return HEX_PARSE_ERROR_TOO_LARGE;
  }
  image.data = calloc((size_t)size, sizeof(uint8_t));
  if (!image.data) {
    fclose(file);
    return -1;
  }

  result = parse_records(file, &image);
  fclose(file);
  if (result < 0) {
    free(image.data);
    return result;
  }
  *payload = image.data;
  *payload_length = (size_t)size;
  *payload_address = image.start;

  return 0;
}
