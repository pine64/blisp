// SPDX-License-Identifier: MIT
#include <argtable3.h>
#include <blisp.h>
#include <blisp_easy.h>
#include <blisp_struct.h>
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>
#include "../cmd.h"
#include "../common.h"
#include "../util.h"
#include "flash_layout.h"
#include "parse_file.h"

static struct arg_file* binary_to_write;
static struct arg_str *port_name, *chip_type;
static struct arg_int *baudrate;
static struct arg_lit* reset;
static struct arg_file* flash_config;
static struct arg_lit* allow_default;
static struct arg_end* end;
static void* cmd_write_argtable[9];
static void cmd_write_args_print_glossary();

typedef union {
  struct bfl_boot_header bl60x_bl70x;
  struct bl808_bootheader_t bl808;
} generated_header_t;

static blisp_return_t program_region(struct blisp_device* device,
                                     const char* name,
                                     const uint8_t* data,
                                     const flash_region_t* region,
                                     blisp_easy_progress_callback callback) {
  printf("Flashing the %s, %" PRIu32 " bytes @ 0x%08" PRIx32 "...\n", name,
         region->length, region->address);
  blisp_return_t ret = blisp_easy_flash_program(device, data, region->address,
                                                region->length, callback);
  if (ret != BLISP_OK) {
    fprintf(stderr,
            "Failed to write the %s, %" PRIu32 " bytes @ 0x%08" PRIx32
            ", ret: %d\n",
            name, region->length, region->address, ret);
  }
  return ret;
}

static blisp_return_t write_generated_header(struct blisp_device* device,
                                             const flash_layout_t* layout) {
  generated_header_t header;
  memset(&header, 0, sizeof(header));
  if (layout->generated_header == BOOT_HEADER_BL808) {
    build_bl808_boot_header(&header.bl808, layout->payload.length);
  } else {
    fill_up_boot_header(&header.bl60x_bl70x);
  }
  return program_region(device, "boot header", (const uint8_t*)&header,
                        &layout->header, NULL);
}

blisp_return_t blisp_flash_firmware(void) {
  struct blisp_device device;
  blisp_return_t ret = BLISP_OK;

  uint32_t baud = DEFAULT_BAUDRATE;
  if (baudrate->count == 1) {
    if (*baudrate->ival < 0) {
      fprintf(stderr, "Baud rate cannot be negative!\n");
      return BLISP_ERR_INVALID_COMMAND;
    } else {
      baud = *baudrate->ival;
    }
  }

  if (access(binary_to_write->filename[0], R_OK) != 0) {
    fprintf(stderr, "Input firmware not found: %s\n", binary_to_write->filename[0]);
    cmd_write_args_print_glossary();
    return BLISP_ERR_CANT_OPEN_FILE;
  }

  ret = blisp_common_init_device(&device, port_name, chip_type, baud);
  if (ret != BLISP_OK) {
    return ret;
  }

  ret = blisp_common_prepare_flash(
      &device, flash_config->count == 1 ? flash_config->filename[0] : NULL,
      allow_default->count != 0);
  if (ret != BLISP_OK) {
    goto exit1;
  }

  parsed_firmware_file_t parsed_file;
  memset(&parsed_file, 0, sizeof(parsed_file));
  int parse_result =
      parse_firmware_file(binary_to_write->filename[0],
                          device.chip->flash_map_address, &parsed_file);
  if (parse_result < 0) {
    fprintf(stderr, "Failed to parse %s, ret: %d\n",
            binary_to_write->filename[0], parse_result);
    // `parse_firmware_file` doesn't return `blisp_return_t`
    // so we default to the generic error.
    ret = BLISP_ERR_UNKNOWN;
    goto exit1;
  }

  flash_layout_t layout;
  flash_layout_result_t layout_result =
      plan_flash_layout(device.chip, &parsed_file, &layout);
  if (layout_result != FLASH_LAYOUT_OK) {
    fprintf(stderr, "Cannot flash %s (%zu bytes, start address 0x%08zx): %s.\n",
            binary_to_write->filename[0], parsed_file.payload_length,
            parsed_file.file_address,
            describe_flash_layout_result(layout_result));
    ret = BLISP_ERR_UNKNOWN;
    goto exit2;
  }

  // Check the payload before touching the boot sector.
  ret = blisp_check_flash_range(&device, layout.payload.address,
                                layout.payload.length);
  if (ret != BLISP_OK) {
    goto exit2;
  }
  if (layout.generated_header != BOOT_HEADER_NONE) {
    if (layout.payload.address < device.sector_size_bytes) {
      fprintf(stderr, "Boot header and firmware share an erase sector.\n");
      ret = BLISP_ERR_FLASH_CONFIG;
      goto exit2;
    }
    ret = write_generated_header(&device, &layout);
    if (ret != BLISP_OK) {
      goto exit2;
    }
  }

  ret = program_region(&device, "firmware", parsed_file.payload,
                       &layout.payload, blisp_common_progress_callback);
  if (ret != BLISP_OK) {
    goto exit2;
  }
  puts(device.chip->xip_sha256_available ? "Verification OK!" : "Program OK!");

  if (reset->count > 0) {
    printf("Resetting the chip.\n");
    ret = blisp_device_reset(&device);
    if (ret != BLISP_OK) {
      fprintf(stderr, "Failed to reset chip, ret: %d\n", ret);
      goto exit2;
    }
  }

  printf("Flash complete!\n");

exit2:
  if (parsed_file.payload != NULL)
    free(parsed_file.payload);
exit1:
  blisp_device_close(&device);

  return ret;
}

blisp_return_t cmd_write_args_init(void) {
  size_t index = 0;

  cmd_write_argtable[index++] =
      arg_rex1(NULL, NULL, "^write$", "write", ARG_REX_ICASE, NULL);
  cmd_write_argtable[index++] = chip_type =
      arg_str1("c", "chip", "<chip_type>", "Chip Type");
  cmd_write_argtable[index++] = port_name =
      arg_str0("p", "port", "<port_name>",
               "Name/Path to the Serial Port (empty for search)");
  cmd_write_argtable[index++] = baudrate =
      arg_int0("b", "baudrate", "<baud rate>",
               "Serial baud rate (default: " XSTR(DEFAULT_BAUDRATE)
               "; 0 selects default on native USB ISP)");
  cmd_write_argtable[index++] = reset =
      arg_lit0(NULL, "reset", "Reset chip after write");
  cmd_write_argtable[index++] = binary_to_write =
      arg_file1(NULL, NULL, "<input>", "Binary to write");
  cmd_write_argtable[index++] = allow_default =
      arg_lit0(NULL, "allow-default-flash-config",
               "Allow fallback settings for unknown BL808 flash IDs");
  cmd_write_argtable[index++] = flash_config =
      arg_file0(NULL, "flash-config", "<conf>",
                "Bouffalo flash config file, overrides the detected flash");
  cmd_write_argtable[index++] = end = arg_end(10);

  if (arg_nullcheck(cmd_write_argtable) != 0) {
    fprintf(stderr, "insufficient memory\n");
    return BLISP_ERR_OUT_OF_MEMORY;
  }
  return BLISP_OK;
}

void cmd_write_args_print_glossary(void) {
  fputs("Usage: blisp", stdout);
  arg_print_syntax(stdout, cmd_write_argtable, "\n");
  puts("Writes firmware to SPI Flash");
  arg_print_glossary(stdout, cmd_write_argtable, "  %-25s %s\n");
}

blisp_return_t cmd_write_parse_exec(int argc, char** argv) {
  int errors = arg_parse(argc, argv, cmd_write_argtable);
  if (errors == 0) {
    return blisp_flash_firmware();
  }
  arg_print_errors(stderr, end, "blisp write");
  cmd_write_args_print_glossary();
  return BLISP_ERR_INVALID_COMMAND;
}

void cmd_write_args_print_syntax(void) {
  arg_print_syntax(stdout, cmd_write_argtable, "\n");
}

void cmd_write_free(void) {
  arg_freetable(cmd_write_argtable,
                sizeof(cmd_write_argtable) / sizeof(cmd_write_argtable[0]));
}

struct cmd cmd_write = {"write", cmd_write_args_init, cmd_write_parse_exec,
                        cmd_write_args_print_syntax, cmd_write_free};
