#ifndef PARSED_FIRMWARE_H_
#define PARSED_FIRMWARE_H_
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

// Contiguous payload and address metadata for BIN, HEX and DFU inputs.

typedef struct {
  bool needs_boot_struct;
  uint8_t* payload;       // The main firmware payload
  size_t payload_length;  // Size of the payload
  size_t file_address;    // Start address as stated by the file, 0 for .bin
  // Subtract the XIP base only for addresses at or above it.
  size_t payload_address;
} parsed_firmware_file_t;
#endif  // PARSED_FIRMWARE_H_
