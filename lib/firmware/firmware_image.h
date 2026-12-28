// SPDX-License-Identifier: MIT
#ifndef BLISP_FIRMWARE_IMAGE_H
#define BLISP_FIRMWARE_IMAGE_H

#include "blisp_firmware.h"
#include "flash_layout.h"
#include "parsed_firmware_file.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * Plan the layout of a parsed `image` and generate its boot header. BLISP_OK
 * moves the payload to `*firmware` and clears `image->payload`.
 *
 * BLISP_ERR_INVALID_FILE means the layout was refused. The caller reports the
 * reason in `*layout_result`, as only it knows where the image came from.
 */
blisp_return_t blisp_firmware_create(const struct blisp_chip* chip,
                                     parsed_firmware_file_t* image,
                                     flash_layout_result_t* layout_result,
                                     struct blisp_firmware** firmware);

#ifdef __cplusplus
}
#endif

#endif  // BLISP_FIRMWARE_IMAGE_H
