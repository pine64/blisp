// SPDX-License-Identifier: MIT
#include "blisp.h"

struct blisp_chip blisp_chip_bl61x = {
    .type = BLISP_CHIP_BL61X,
    .type_str = "bl808",
    .usb_isp_available = true,
    .default_xtal = "-", // ?
    .handshake_byte_multiplier = 0.003f,
    .get_eflash_loader = NULL,
    // FLASH_XIP_BASE in Bouffalo SDK drivers/lhal/include/bflb_flash.h
    .flash_map_address = 0xA0000000
};
