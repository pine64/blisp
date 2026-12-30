// SPDX-License-Identifier: MIT
#include "blisp_context.h"
#include <stdarg.h>
#include <stdio.h>
#include "blisp_protocol.h"
#include "blisp_util.h"

#define LOG_LINE_MAX_BYTES 1024

#ifdef _MSC_VER
#define BLISP_THREAD_LOCAL __declspec(thread)
#else
#define BLISP_THREAD_LOCAL _Thread_local
#endif

static BLISP_THREAD_LOCAL const struct blisp_callbacks* active_callbacks;

const struct blisp_callbacks* blisp_context_swap(
    const struct blisp_callbacks* callbacks) {
  const struct blisp_callbacks* previous = active_callbacks;
  active_callbacks = callbacks;
  return previous;
}

static void log_line(blisp_log_level_t level,
                     const char* format,
                     va_list args) {
  if (active_callbacks != NULL && active_callbacks->log != NULL) {
    char line[LOG_LINE_MAX_BYTES];
    vsnprintf(line, sizeof(line), format, args);
    active_callbacks->log(active_callbacks->user_data, level, line);
    return;
  }
  FILE* stream = level == BLISP_LOG_INFO ? stdout : stderr;
  if (stream == stderr) {
    // Keep both streams in order when they share a terminal.
    fflush(stdout);
  }
  vfprintf(stream, format, args);
  fputc('\n', stream);
}

void blisp_log(blisp_log_level_t level, const char* format, ...) {
  va_list args;
  va_start(args, format);
  log_line(level, format, args);
  va_end(args);
}

void blisp_dlog(const char* format, ...) {
  va_list args;
  va_start(args, format);
  log_line(BLISP_LOG_WARN, format, args);
  va_end(args);
}

void blisp_report_progress(blisp_stage_t stage, uint32_t done, uint32_t total) {
  if (active_callbacks != NULL && active_callbacks->progress != NULL) {
    active_callbacks->progress(active_callbacks->user_data, stage, done, total);
  }
}

bool blisp_is_cancelled(void) {
  return active_callbacks != NULL && active_callbacks->is_cancelled != NULL &&
         active_callbacks->is_cancelled(active_callbacks->user_data);
}

blisp_return_t blisp_check_cancelled(void) {
  return blisp_is_cancelled() ? BLISP_ERR_CANCELLED : BLISP_OK;
}

void blisp_update_progress(const struct blisp_progress* progress,
                           uint32_t done_bytes) {
  if (progress == NULL) {
    return;
  }
  if (progress->callback != NULL) {
    progress->callback(done_bytes, progress->total_bytes);
  }
  blisp_report_progress(progress->stage, done_bytes, progress->total_bytes);
}
