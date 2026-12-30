// SPDX-License-Identifier: MIT
#include <argtable3.h>
#include <blisp_session.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../cmd.h"
#include "../common.h"
#include "firmware_image.h"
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
static void cmd_write_args_print_glossary(void);

static blisp_return_t load_firmware(const struct blisp_chip* chip,
                                    const char* path,
                                    struct blisp_firmware** firmware) {
  parsed_firmware_file_t image;
  memset(&image, 0, sizeof(image));
  int parse_result = parse_firmware_file(path, chip->flash_map_address, &image);
  if (parse_result < 0) {
    fprintf(stderr, "Failed to parse %s, ret: %d\n", path, parse_result);
    // `parse_firmware_file` doesn't return `blisp_return_t`
    // so we default to the generic error.
    return BLISP_ERR_UNKNOWN;
  }

  flash_layout_result_t layout_result;
  blisp_return_t ret =
      blisp_firmware_create(chip, &image, &layout_result, firmware);
  if (ret == BLISP_ERR_INVALID_FILE) {
    fprintf(stderr, "Cannot flash %s (%zu bytes, start address 0x%08zx): %s.\n",
            path, image.payload_length, image.file_address,
            describe_flash_layout_result(layout_result));
    ret = BLISP_ERR_UNKNOWN;
  }
  free(image.payload);
  return ret;
}

static blisp_return_t write_firmware_file(struct blisp_session* session,
                                          const struct blisp_chip* chip,
                                          const char* path) {
  struct blisp_firmware* firmware = NULL;
  blisp_return_t ret = load_firmware(chip, path, &firmware);
  if (ret != BLISP_OK) {
    return ret;
  }
  bool verified = false;
  ret = blisp_session_write_firmware(session, firmware, &verified);
  blisp_firmware_free(firmware);
  if (ret == BLISP_OK) {
    puts(verified ? "Verification OK!" : "Program OK!");
  }
  return ret;
}

blisp_return_t blisp_flash_firmware(void) {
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

  const struct blisp_chip* chip;
  struct blisp_session* session;
  blisp_return_t ret =
      blisp_common_open_session(port_name, chip_type, baud, &chip, &session);
  if (ret != BLISP_OK) {
    return ret;
  }
  ret =
      blisp_common_prepare_session(session, chip, flash_config, allow_default);
  if (ret == BLISP_OK) {
    ret = write_firmware_file(session, chip, binary_to_write->filename[0]);
  }
  if (ret == BLISP_OK && reset->count > 0) {
    ret = blisp_session_reset(session);
  }
  if (ret == BLISP_OK) {
    printf("Flash complete!\n");
  }
  blisp_session_close(session);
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
               "Allow fallback settings for unknown BL808 or BL606P flash IDs");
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
