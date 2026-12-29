// SPDX-License-Identifier: MIT
#include "common.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "flash_config_file.h"

struct progress_printer {
  blisp_stage_t last_stage;
  uint32_t last_done_bytes;
  bool is_after_erase;
};

static void print_progress(void* user_data,
                           blisp_stage_t stage,
                           uint32_t done_bytes,
                           uint32_t total_bytes) {
  struct progress_printer* printer = user_data;
  if (stage == BLISP_STAGE_ERASE) {
    printer->is_after_erase = true;
    return;
  }
  if (stage == BLISP_STAGE_BOOT_HEADER) {
    return;
  }
  // The library repeats the write position when the erase of a block ends.
  bool is_repeat = printer->is_after_erase && stage == printer->last_stage &&
                   done_bytes == printer->last_done_bytes;
  printer->last_stage = stage;
  printer->last_done_bytes = done_bytes;
  printer->is_after_erase = false;
  if (!is_repeat) {
    printf("%" PRIu32 "b / %" PRIu32 " (%.2f%%)\n", done_bytes, total_bytes,
           (((float)done_bytes / (float)total_bytes) * 100.0f));
  }
}

static const struct blisp_chip* find_chip(const char* name) {
  static const struct blisp_chip* const chips[] = {
      &blisp_chip_bl60x, &blisp_chip_bl70x, &blisp_chip_bl606p,
      &blisp_chip_bl808};
  for (size_t i = 0; i < sizeof(chips) / sizeof(chips[0]); i++) {
    if (strcmp(name, chips[i]->type_str) == 0) {
      return chips[i];
    }
  }
  return NULL;
}

blisp_return_t blisp_common_open_session(struct arg_str* port_name,
                                         struct arg_str* chip_type,
                                         uint32_t baudrate,
                                         const struct blisp_chip** chip,
                                         struct blisp_session** session) {
  // Outlives the session, whose callbacks refer to it.
  static struct progress_printer printer;
  printer = (struct progress_printer){.last_stage = BLISP_STAGE_PREPARE};

  *chip = find_chip(chip_type->sval[0]);
  if (*chip == NULL) {
    fprintf(stderr, "Chip type is invalid.\n");
    return BLISP_ERR_INVALID_CHIP_TYPE;
  }
  const struct blisp_session_options options = {
      .chip = (*chip)->type,
      .port_name = port_name->count == 1 ? port_name->sval[0] : NULL,
      .baud_rate = baudrate,
      .callbacks = {.user_data = &printer, .progress = print_progress}};
  return blisp_session_open(&options, session);
}

blisp_return_t blisp_common_prepare_session(struct blisp_session* session,
                                            const struct blisp_chip* chip,
                                            struct arg_file* flash_config,
                                            struct arg_lit* allow_default) {
  const bool has_config = flash_config->count == 1;
  const bool is_bl808 = blisp_chip_is_bl808_family(chip);
  struct blisp_flash_options options = {.allow_default =
                                            allow_default->count != 0};
  if (options.allow_default && (has_config || !is_bl808)) {
    fprintf(stderr, "--allow-default-flash-config requires bl808 or bl606p "
                    "and cannot be combined with --flash-config.\n");
    return BLISP_ERR_FLASH_CONFIG;
  }

  uint8_t* config_contents = NULL;
  if (has_config) {
    static const uint8_t unread_config[1] = {0};
    options.config_name = flash_config->filename[0];
    options.config_data = unread_config;
    // The library rejects a config for any other chip without parsing it, and
    // that error matters more than whether the file can be read.
    if (is_bl808) {
      blisp_return_t ret = blisp_read_flash_config_file(
          options.config_name, &config_contents, &options.config_size_bytes);
      if (ret != BLISP_OK) {
        return ret;
      }
      options.config_data = config_contents;
    }
  }

  blisp_return_t ret = blisp_session_prepare(session, &options);
  free(config_contents);
  if (ret == BLISP_ERR_FLASH_CONFIG && !has_config) {
    fprintf(stderr, "Use --flash-config <file> or "
                    "--allow-default-flash-config.\n");
  }
  // A malformed config file exits with the generic error code.
  return ret == BLISP_ERR_INVALID_FILE ? BLISP_ERR_UNKNOWN : ret;
}
