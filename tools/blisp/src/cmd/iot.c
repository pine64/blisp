#include <argtable3.h>
#include <blisp_easy.h>
#include <inttypes.h>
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

static blisp_return_t run_iot(void) {
  struct blisp_device device;
  blisp_return_t ret;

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

  ret = blisp_common_init_device(&device, port_name, chip_type, baud);
  if (ret != BLISP_OK) {
    free(data);
    return ret;
  }
  ret = blisp_common_prepare_flash(
      &device, flash_config->count == 1 ? flash_config->filename[0] : NULL,
      allow_default->count != 0);
  if (ret != BLISP_OK) {
    fprintf(stderr, "Failed to initialize device, ret: %d\n", ret);
    goto done;
  }

  if (chiperase->count) {
    printf("Performing a chip erase, this might take a while...\n");
    ret = blisp_device_chip_erase(&device);
    if (ret == BLISP_OK) {
      printf("Erase complete!\n");
    } else {
      fprintf(stderr, "Failed to erase, ret: %d\n", ret);
    }
    goto done;
  }

  printf("Erasing the area, this might take a while...\n");
  ret = blisp_device_flash_erase(&device, flash_location,
                                 flash_location + data_size - 1);
  if (ret != BLISP_OK) {
    fprintf(stderr, "Failed to erase, ret: %d\n", ret);
    goto done;
  }

  printf("Writing the data...\n");
  struct blisp_easy_transport data_transport =
      blisp_easy_transport_new_from_memory(data, data_size);

  ret = blisp_easy_flash_write(&device, &data_transport, flash_location,
                               data_size, blisp_common_progress_callback);
  if (ret != BLISP_OK) {
    fprintf(stderr, "Failed to write data to flash, ret: %d\n", ret);
    goto done;
  }

  printf("Checking program...\n");
  ret = blisp_device_program_check(&device);
  if (ret != BLISP_OK) {
    fprintf(stderr, "Failed to check program, ret: %d\n", ret);
    goto done;
  }
  printf("Program OK!\n");

  if (device.chip->xip_sha256_available) {
    printf("Verifying the flash contents...\n");
    ret = blisp_easy_flash_verify(&device, data, flash_location, data_size);
    if (ret == BLISP_ERR_VERIFY_FAILED) {
      fprintf(stderr,
              "Verification failed, flash at 0x%08" PRIx32
              " differs from \"%s\".\n",
              flash_location, single_download->filename[0]);
      goto done;
    } else if (ret != BLISP_OK) {
      fprintf(stderr,
              "Failed to verify %" PRIu32 " bytes of flash at 0x%08" PRIx32
              ", ret: %d\n",
              data_size, flash_location, ret);
      goto done;
    }
    printf("Verify OK!\n");
  }

  if (reset->count > 0) {
    printf("Resetting the chip.\n");
    ret = blisp_device_reset(&device);
    if (ret != BLISP_OK) {
      fprintf(stderr, "Failed to reset chip, ret: %d\n", ret);
      goto done;
    }
  }
  printf("Download complete!\n");

done:
  free(data);
  blisp_device_close(&device);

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
               "Allow fallback settings for unknown BL808 flash IDs");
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
