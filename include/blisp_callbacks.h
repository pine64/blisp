// SPDX-License-Identifier: MIT
#ifndef BLISP_CALLBACKS_H
#define BLISP_CALLBACKS_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
  BLISP_LOG_ERROR = 0,
  BLISP_LOG_WARN = 1,
  BLISP_LOG_INFO = 2,
  BLISP_LOG_DEBUG = 3,
} blisp_log_level_t;

typedef enum {
  BLISP_STAGE_PREPARE = 0,      // Uploading the flash loader
  BLISP_STAGE_ERASE = 1,        // Cannot be interrupted; reported as 0 of 0
  BLISP_STAGE_BOOT_HEADER = 2,  // Writing a generated boot header
  BLISP_STAGE_WRITE = 3,
  BLISP_STAGE_READ = 4,
} blisp_stage_t;

/**
 * Any function may be NULL. All run on the thread that called blisp and must
 * not call back into it.
 */
struct blisp_callbacks {
  void* user_data;
  // `message` is a finished UTF-8 or ASCII string without a trailing newline,
  // valid only during the call. When NULL, INFO goes to stdout and every other
  // level to stderr.
  void (*log)(void* user_data, blisp_log_level_t level, const char* message);
  // `done` and `total` are bytes. A `total` of zero means unknown.
  void (*progress)(void* user_data,
                   blisp_stage_t stage,
                   uint32_t done,
                   uint32_t total);
  // Polled between commands and blocks. Returning true ends the operation with
  // BLISP_ERR_CANCELLED.
  bool (*is_cancelled)(void* user_data);
};

/**
 * Receives one block of flash data in address order. `data` is valid only
 * during the call. Return false to stop the read.
 */
typedef bool (*blisp_data_callback)(void* user_data,
                                    const uint8_t* data,
                                    uint32_t size_bytes);

#endif  // BLISP_CALLBACKS_H
