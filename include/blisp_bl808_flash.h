// SPDX-License-Identifier: MIT
#ifndef BLISP_BL808_FLASH_H
#define BLISP_BL808_FLASH_H

#include <stdint.h>
#include "blisp.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BL808_JEDEC_ID_SIZE BLISP_JEDEC_ID_SIZE

struct bl808_spi_flash_cfg_t;

struct bl808_flash_info {
  // BL808 SF_IO_* selection (SDK drivers/lhal/src/flash/bflb_sf_ctrl.h).
  uint8_t pin_cfg;
  // Manufacturer, memory type and capacity code
  uint8_t jedec_id[BL808_JEDEC_ID_SIZE];
  // Flash size in bytes, or zero for an unknown capacity code.
  uint32_t capacity;
};

/**
 * Probe the eFuse pin selection first, then try other BL808 layouts on a
 * blank JEDEC ID. A command error stops the probe. Returns BLISP_OK with
 * `info` populated, or BLISP_ERR_DEVICE_NOT_FOUND if all IDs were blank.
 */
blisp_return_t bl808_flash_detect(struct blisp_device* device,
                                  uint32_t sw_usage_0,
                                  struct bl808_flash_info* info);

/**
 * Use `user_cfg` if supplied, otherwise look up the detected JEDEC ID.
 * An unknown ID without an explicit configuration requires `allow_default`.
 * Returns BLISP_ERR_FLASH_CONFIG for invalid geometry or a refused fallback.
 */
blisp_return_t bl808_flash_configure(
    struct blisp_device* device,
    const struct bl808_flash_info* info,
    const struct bl808_spi_flash_cfg_t* user_cfg,
    bool allow_default);

#ifdef __cplusplus
}
#endif

#endif  // BLISP_BL808_FLASH_H
