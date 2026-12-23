// SPDX-License-Identifier: MIT
#include <inttypes.h>
#include <string.h>
#include "blisp_protocol.h"
#include "blisp_util.h"

// Only the first three payload bytes form the JEDEC ID. The fourth differs
// between the BL808 ROM and SDK examples/boot2_isp/bflb_eflash_loader_cmds.c.
#define JEDEC_ID_RESPONSE_SIZE (BLISP_JEDEC_ID_SIZE + 1)

// SDK drivers/lhal/src/bflb_flash.c: flash_get_size_from_jedecid uses
// the low five bits as log2(bytes). Some Macronix IDs also set bit 5.
#define CAPACITY_CODE_LOG2_MASK 0x1F
#define CAPACITY_CODE_FLAG_1V8 0x20
#define CAPACITY_LOG2_MIN 16  // Minimum recognised capacity: 64 KiB

static bool is_blank_jedec_id(const uint8_t jedec_id[BLISP_JEDEC_ID_SIZE]) {
  for (size_t i = 0; i + 1 < BLISP_JEDEC_ID_SIZE; i++) {
    if (jedec_id[i] == jedec_id[i + 1] &&
        (jedec_id[i] == 0x00 || jedec_id[i] == 0xFF)) {
      return true;
    }
  }
  return false;
}

static uint32_t decode_capacity(uint8_t capacity_code) {
  uint8_t log2_size = capacity_code & CAPACITY_CODE_LOG2_MASK;
  bool has_unknown_bits =
      (capacity_code & ~(CAPACITY_CODE_LOG2_MASK | CAPACITY_CODE_FLAG_1V8)) !=
      0;
  if (has_unknown_bits || log2_size < CAPACITY_LOG2_MIN) {
    return 0;
  }
  return UINT32_C(1) << log2_size;
}

blisp_return_t blisp_device_read_jedec_id(
    struct blisp_device* device,
    uint8_t jedec_id[BLISP_JEDEC_ID_SIZE]) {
  int ret = blisp_send_command(device, BLISP_CMD_FLASH_READ_JEDECID, NULL, 0,
                               true);
  if (ret != BLISP_OK) {
    return (blisp_return_t)ret;
  }
  ret = blisp_receive_response(device, true);
  if (ret < 0) {
    return (blisp_return_t)ret;
  }
  if (ret != JEDEC_ID_RESPONSE_SIZE) {
    blisp_dlog("Expected %d JEDEC response bytes, got %d",
               JEDEC_ID_RESPONSE_SIZE, ret);
    return BLISP_ERR_INVALID_RESPONSE;
  }
  memcpy(jedec_id, device->rx_buffer, BLISP_JEDEC_ID_SIZE);
  if (is_blank_jedec_id(jedec_id)) {
    return BLISP_ERR_DEVICE_NOT_FOUND;
  }
  uint32_t capacity = decode_capacity(jedec_id[2]);
  if (capacity) {
    device->flash_limit_bytes = capacity;
  } else {
    blisp_dlog("Warning: unknown JEDEC capacity code 0x%02x", jedec_id[2]);
  }
  return BLISP_OK;
}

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
