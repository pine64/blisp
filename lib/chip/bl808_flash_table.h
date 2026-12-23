// SPDX-License-Identifier: MIT
#ifndef BLISP_BL808_FLASH_TABLE_H
#define BLISP_BL808_FLASH_TABLE_H

#include <stdint.h>
#include "blisp_bl808_flash.h"
#include "blisp_struct.h"

/**
 * Return the matching SDK flash parameters, or NULL for an unlisted ID.
 */
const struct bl808_spi_flash_cfg_t* bl808_flash_table_find(
    const uint8_t jedec_id[BL808_JEDEC_ID_SIZE]);

#endif  // BLISP_BL808_FLASH_TABLE_H
