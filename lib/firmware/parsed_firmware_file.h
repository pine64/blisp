#ifndef PARSED_FIRMWARE_H_
#define PARSED_FIRMWARE_H_
#include <stdint.h>
#include <stdio.h>
#include "blisp_firmware.h"

// Contiguous payload and address metadata for BIN, HEX and DFU inputs.

typedef struct {
  uint8_t* payload;       // The main firmware payload
  size_t payload_length;  // Size of the payload
  size_t file_address;    // Start address as stated by the file, 0 for .bin
  // Subtract the XIP base only for addresses at or above it.
  size_t payload_address;
  bool has_dfu_suffix;
  struct blisp_dfu_suffix dfu_suffix;  // Valid only when has_dfu_suffix is true
} parsed_firmware_file_t;
#endif  // PARSED_FIRMWARE_H_
