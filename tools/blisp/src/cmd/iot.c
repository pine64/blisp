#include <argtable3.h>
#include <blisp_session.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>

#include "../cmd.h"
#include "../common.h"

#include "parse_file.h"
static struct arg_file* single_download;
static struct arg_int* single_download_location;
static struct arg_str *port_name, *chip_type;
static struct arg_int* baudrate;
static struct arg_lit* reset;
static struct arg_lit* chiperase;
static struct arg_file* flash_config;
static struct arg_lit* allow_default;
static struct arg_end* end;
static void* cmd_iot_argtable[11];

static blisp_return_t write_data(struct blisp_session* session,
                                 const uint8_t* data,
                                 uint32_t data_size,
                                 uint32_t flash_location) {
  bool verified = false;
  blisp_return_t ret =
      blisp_session_write(session, flash_location, data, data_size, &verified);
  if (ret != BLISP_OK) {
    fprintf(stderr,
            "Failed to write %" PRIu32
            " bytes of \"%s\" to flash at 0x%08" PRIx32 ", ret: %d\n",
            data_size, single_download->filename[0], flash_location, ret);
    return ret;
  }
  puts(verified ? "Verify OK!" : "Program OK!");

  if (reset->count > 0) {
    ret = blisp_session_reset(session);
    if (ret != BLISP_OK) {
      return ret;
    }
  }
  printf("Download complete!\n");
  return BLISP_OK;
}

static blisp_return_t run_iot(void) {
  uint32_t baud = DEFAULT_BAUDRATE;
  if (baudrate->count == 1) {
    if (*baudrate->ival < 0) {
      fprintf(stderr, "Baud rate cannot be negative!\n");
      return BLISP_ERR_INVALID_COMMAND;
    } else {
      baud = *baudrate->ival;
    }
  }

  if (single_download_location->count == 1 &&
      *single_download_location->ival < 0) {
    fprintf(stderr, "Single download offset cannot be negative: %d\n",
            *single_download_location->ival);
    return BLISP_ERR_INVALID_COMMAND;
  }

  uint32_t flash_location = 0;
  uint8_t* data = NULL;
  uint32_t data_size = 0;
  if (!chiperase->count) {
    flash_location = (uint32_t)*single_download_location->ival;
    const char* path = single_download->filename[0];
    ssize_t length =
        get_file_contents_bounded(path, &data, UINT32_MAX - flash_location);
    if (length < 0) {
      return length == PARSED_ERROR_OUT_OF_MEMORY ? BLISP_ERR_OUT_OF_MEMORY
                                                  : BLISP_ERR_CANT_OPEN_FILE;
    }
    if (length == 0) {
      fprintf(stderr, "Data file \"%s\" is empty.\n", path);
      return BLISP_ERR_CANT_OPEN_FILE;
    }
    data_size = (uint32_t)length;
  }

  const struct blisp_chip* chip;
  struct blisp_session* session;
  blisp_return_t ret =
      blisp_common_open_session(port_name, chip_type, baud, &chip, &session);
  if (ret != BLISP_OK) {
    free(data);
    return ret;
  }
  ret =
      blisp_common_prepare_session(session, chip, flash_config, allow_default);
  if (ret != BLISP_OK) {
    fprintf(stderr, "Failed to initialize device, ret: %d\n", ret);
  } else if (chiperase->count) {
    ret = blisp_session_erase_chip(session);
  } else {
    ret = write_data(session, data, data_size, flash_location);
  }
  free(data);
  blisp_session_close(session);

  return ret;
}

static blisp_return_t cmd_iot_args_init(void) {
  size_t index = 0;

  cmd_iot_argtable[index++] =
      arg_rex1(NULL, NULL, "^iot$", "iot", ARG_REX_ICASE, NULL);
  cmd_iot_argtable[index++] = chip_type =
      arg_str1("c", "chip", "<chip_type>", "Chip Type");
  cmd_iot_argtable[index++] = port_name =
      arg_str0("p", "port", "<port_name>",
               "Name/Path to the Serial Port (empty for search)");
  cmd_iot_argtable[index++] = baudrate =
      arg_int0("b", "baudrate", "<baud rate>",
               "Serial baud rate (default: " XSTR(
                   DEFAULT_BAUDRATE) "; 0 selects default on native USB ISP)");
  cmd_iot_argtable[index++] = reset =
      arg_lit0(NULL, "reset", "Reset chip after write");
  cmd_iot_argtable[index++] = chiperase =
      arg_lit0(NULL, "chiperase",
               "Do not write any data; erase the entire chip instead");
  cmd_iot_argtable[index++] = single_download =
      arg_file0("s", "single-down", "<file>", "Single download file");
  cmd_iot_argtable[index++] = single_download_location =
      arg_int0("l", "single-down-loc", NULL, "Single download offset");
  cmd_iot_argtable[index++] = allow_default =
      arg_lit0(NULL, "allow-default-flash-config",
               "Allow fallback settings for unknown BL808 or BL606P flash IDs");
  cmd_iot_argtable[index++] = flash_config =
      arg_file0(NULL, "flash-config", "<conf>",
                "Bouffalo flash config file, overrides the detected flash");
  cmd_iot_argtable[index++] = end = arg_end(10);

  if (arg_nullcheck(cmd_iot_argtable) != 0) {
    fprintf(stderr, "insufficient memory\n");
    return BLISP_ERR_OUT_OF_MEMORY;
  }
  return BLISP_OK;
}

static void cmd_iot_args_print_glossary(void) {
  fputs("Usage: blisp", stdout);
  arg_print_syntax(stdout, cmd_iot_argtable, "\n");
  puts("Flashes firmware as Bouffalo's DevCube");
  arg_print_glossary(stdout, cmd_iot_argtable, "  %-25s %s\n");
}

static blisp_return_t cmd_iot_parse_exec(int argc, char** argv) {
  if (arg_parse(argc, argv, cmd_iot_argtable) != 0) {
    arg_print_errors(stderr, end, argv[0]);
  } else {
    const int required = chiperase->count ? 0 : 1;
    if (single_download->count == required &&
        single_download_location->count == required) {
      return run_iot();
    }
    fprintf(stderr,
            "Specify either --chiperase or both --single-down and "
            "--single-down-loc.\n");
  }
  cmd_iot_args_print_glossary();
  return BLISP_ERR_INVALID_COMMAND;
}

static void cmd_iot_args_print_syntax(void) {
  arg_print_syntax(stdout, cmd_iot_argtable, "\n");
}

static void cmd_iot_free(void) {
  arg_freetable(cmd_iot_argtable,
                sizeof(cmd_iot_argtable) / sizeof(cmd_iot_argtable[0]));
}

struct cmd cmd_iot = {"iot", cmd_iot_args_init, cmd_iot_parse_exec,
                      cmd_iot_args_print_syntax, cmd_iot_free};
