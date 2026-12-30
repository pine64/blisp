// SPDX-License-Identifier: MIT
// Callbacks of the operation running on the current thread.
#ifndef BLISP_CONTEXT_H
#define BLISP_CONTEXT_H

#include <stdbool.h>
#include <stdint.h>
#include "blisp_callbacks.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Make `callbacks` active on this thread and return the previous value, which
 * the caller restores when its operation ends. NULL selects the defaults:
 * console logging, no progress and no cancellation. The struct must outlive
 * its time as the active value.
 */
const struct blisp_callbacks* blisp_context_swap(
    const struct blisp_callbacks* callbacks);

// Log one line. `format` has no trailing newline. Long lines are truncated.
#if defined(__GNUC__)
__attribute__((format(printf, 2, 3)))
#endif
void blisp_log(blisp_log_level_t level, const char* format, ...);

void blisp_report_progress(blisp_stage_t stage, uint32_t done, uint32_t total);
bool blisp_is_cancelled(void);

#ifdef __cplusplus
}
#endif

#endif  // BLISP_CONTEXT_H
