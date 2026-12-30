// SPDX-License-Identifier: MIT
#ifndef _BLISP_CHIP_H
#define _BLISP_CHIP_H

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum blisp_chip_type {
  BLISP_CHIP_BL60X,
  BLISP_CHIP_BL70X,
  BLISP_CHIP_BL606P,
  BLISP_CHIP_BL808,
  BLISP_CHIP_BL61X,
};

struct blisp_chip {  // TODO: Move elsewhere?
  enum blisp_chip_type type;
  const char* type_str;
  bool usb_isp_available;
  float handshake_byte_multiplier;
  const char* default_xtal;  // TODO: Make this selectable
  int64_t (*load_eflash_loader)(uint8_t clk_type, uint8_t** firmware_buf_ptr);
  uint32_t tcm_address;
  // Base address of the flash XIP window.
  uint32_t flash_map_address;
  // Whether blisp uses XIP SHA-256 for this target.
  bool xip_sha256_available;
};

extern struct blisp_chip blisp_chip_bl60x;
extern struct blisp_chip blisp_chip_bl70x;
extern struct blisp_chip blisp_chip_bl808;
extern struct blisp_chip blisp_chip_bl606p;
extern struct blisp_chip blisp_chip_bl61x;

// The BL606P has the BL808's boot ROM protocol, flash settings and boot header.
static inline bool blisp_chip_is_bl808_family(const struct blisp_chip* chip) {
  return chip->type == BLISP_CHIP_BL808 || chip->type == BLISP_CHIP_BL606P;
}

extern struct bl808_bootheader_t bl808_header;
void fill_crcs(struct bl808_bootheader_t *bh);

#ifdef __cplusplus
}
#endif

#endif
