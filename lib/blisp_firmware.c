// SPDX-License-Identifier: MIT
#include "blisp_firmware.h"

blisp_return_t blisp_firmware_load(blisp_firmware_format_t format,
                                   const uint8_t* data,
                                   size_t size_bytes,
                                   enum blisp_chip_type chip,
                                   const struct blisp_callbacks* callbacks,
                                   struct blisp_firmware** firmware) {
  (void)format; (void)data; (void)size_bytes; (void)chip; (void)callbacks;
  *firmware = NULL;
  return BLISP_ERR_NOT_IMPLEMENTED;
}

struct blisp_firmware_layout blisp_firmware_get_layout(
    const struct blisp_firmware* firmware) {
  (void)firmware;
  return (struct blisp_firmware_layout){0};
}

const uint8_t* blisp_firmware_get_header(
    const struct blisp_firmware* firmware) {
  (void)firmware;
  return NULL;
}

const uint8_t* blisp_firmware_get_payload(
    const struct blisp_firmware* firmware) {
  (void)firmware;
  return NULL;
}

enum blisp_chip_type blisp_firmware_get_chip(
    const struct blisp_firmware* firmware) {
  (void)firmware;
  return BLISP_CHIP_BL60X;
}

void blisp_firmware_free(struct blisp_firmware* firmware) { (void)firmware; }

blisp_return_t blisp_flash_config_parse(const char* name,
                                        const uint8_t* data,
                                        size_t size_bytes,
                                        struct bl808_spi_flash_cfg_t* config) {
  (void)name; (void)data; (void)size_bytes; (void)config;
  return BLISP_ERR_NOT_IMPLEMENTED;
}
