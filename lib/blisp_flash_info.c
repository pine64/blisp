// SPDX-License-Identifier: MIT
#include <inttypes.h>
#include <string.h>
#include "blisp_protocol.h"
#include "blisp_util.h"

blisp_return_t blisp_check_flash_range(const struct blisp_device* device,
                                       uint32_t address,
                                       uint64_t size_bytes) {
  if (!size_bytes || address >= device->flash_limit_bytes ||
      size_bytes > device->flash_limit_bytes - address) {
    blisp_dlog("Invalid flash range: %" PRIu64 " bytes at 0x%08" PRIx32
               " (limit %" PRIu64 " bytes)",
               size_bytes, address, device->flash_limit_bytes);
    return BLISP_ERR_INVALID_COMMAND;
  }
  return BLISP_OK;
}
