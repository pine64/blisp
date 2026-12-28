// SPDX-License-Identifier: MIT
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "blisp_easy.h"
#include "blisp_protocol.h"
#include "blisp_sha256.h"
#include "blisp_util.h"

// The ROM replies after hashing the entire range. A BL808 took 863 ms
// to hash 1 MiB. Budget 100 bytes/ms plus command latency.
#define XIP_SHA256_MIN_BYTES_PER_MS 100
#define XIP_SHA256_BASE_TIMEOUT_MS 2000

// SDK boot2_isp/bflb_eflash_loader_cmds.c: XIP SHA takes a little-endian
// flash offset and length, each 32 bits.
#define XIP_SHA256_PAYLOAD_SIZE 8

static blisp_return_t send_xip_mode_command(struct blisp_device* device,
                                            enum blisp_command command) {
  blisp_return_t ret =
      blisp_send_command(device, (uint8_t)command, NULL, 0, true);
  if (ret != BLISP_OK) {
    return ret;
  }
  return blisp_receive_response(device, false);
}

static blisp_return_t read_xip_sha256(struct blisp_device* device,
                                      uint32_t start_address,
                                      uint32_t length,
                                      uint8_t digest[BLISP_SHA256_SIZE]) {
  uint8_t payload[XIP_SHA256_PAYLOAD_SIZE];
  blisp_store_u32_le(&payload[0], start_address);
  blisp_store_u32_le(&payload[4], length);

  int ret = blisp_send_command(device, BLISP_CMD_FLASH_XIP_READSHA, payload,
                               sizeof(payload), true);
  if (ret != BLISP_OK) {
    return ret;
  }

  uint32_t timeout_ms =
      XIP_SHA256_BASE_TIMEOUT_MS + length / XIP_SHA256_MIN_BYTES_PER_MS;
  ret = blisp_receive_response_timeout(device, true, timeout_ms);
  if (ret < BLISP_OK) {
    return ret;
  }
  if (ret != BLISP_SHA256_SIZE) {
    blisp_dlog("Expected a SHA-256 of %d bytes, received %d bytes",
               BLISP_SHA256_SIZE, ret);
    return BLISP_ERR_INVALID_RESPONSE;
  }
  memcpy(digest, device->rx_buffer, BLISP_SHA256_SIZE);
  return BLISP_OK;
}

blisp_return_t blisp_device_flash_xip_sha256(
    struct blisp_device* device,
    uint32_t start_address,
    uint32_t length,
    uint8_t digest[BLISP_SHA256_SIZE]) {
  if (!device->chip->xip_sha256_available) {
    return BLISP_ERR_NOT_IMPLEMENTED;
  }
  if (!digest || blisp_check_flash_range(device, start_address, length)) {
    return BLISP_ERR_INVALID_COMMAND;
  }

  blisp_return_t ret = send_xip_mode_command(device, BLISP_CMD_XIP_READ_START);
  if (ret != BLISP_OK) {
    blisp_dlog("Failed to enter XIP mode, ret: %d", ret);
    if (ret != BLISP_ERR_CHIP_ERR) {
      // The ROM may have entered XIP despite the missing ACK.
      blisp_discard_input(device);
      blisp_return_t cleanup =
          send_xip_mode_command(device, BLISP_CMD_XIP_READ_FINISH);
      if (cleanup != BLISP_OK) {
        blisp_dlog("XIP cleanup failed, ret: %d", cleanup);
      }
    }
    return ret;
  }

  ret = read_xip_sha256(device, start_address, length, digest);
  if (ret != BLISP_OK) {
    blisp_dlog("Failed to read the SHA-256 of %" PRIu32
               " bytes of flash at 0x%08" PRIx32 ", ret: %d",
               length, start_address, ret);
    blisp_discard_input(device);
  }

  blisp_return_t finish_ret =
      send_xip_mode_command(device, BLISP_CMD_XIP_READ_FINISH);
  if (finish_ret != BLISP_OK) {
    blisp_dlog("Failed to leave XIP mode, ret: %d", finish_ret);
  }
  return ret != BLISP_OK ? ret : finish_ret;
}

static void log_digest(const char* label,
                       const uint8_t digest[BLISP_SHA256_SIZE]) {
  char hex[2 * BLISP_SHA256_SIZE + 1];
  for (size_t i = 0; i < BLISP_SHA256_SIZE; i++) {
    snprintf(&hex[2 * i], sizeof("00"), "%02x", digest[i]);
  }
  blisp_dlog("%s%s", label, hex);
}

blisp_return_t blisp_easy_flash_verify(struct blisp_device* device,
                                       const uint8_t* data,
                                       uint32_t flash_location,
                                       uint32_t data_size) {
  return blisp_compare_flash(device, data, flash_location, data_size, true);
}

blisp_return_t blisp_compare_flash(struct blisp_device* device,
                                   const uint8_t* data,
                                   uint32_t flash_location,
                                   uint32_t data_size,
                                   bool report_mismatch) {
  if (!data) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  uint8_t flash_digest[BLISP_SHA256_SIZE];
  blisp_return_t ret = blisp_device_flash_xip_sha256(device, flash_location,
                                                     data_size, flash_digest);
  if (ret != BLISP_OK) {
    return ret;
  }

  uint8_t expected_digest[BLISP_SHA256_SIZE];
  blisp_sha256_calculate(data, data_size, expected_digest);

  if (memcmp(flash_digest, expected_digest, BLISP_SHA256_SIZE) == 0) {
    return BLISP_OK;
  }
  if (report_mismatch) {
    blisp_dlog("SHA-256 mismatch for %" PRIu32
               " bytes of flash at 0x%08" PRIx32,
               data_size, flash_location);
    log_digest("  expected: ", expected_digest);
    log_digest("  flash:    ", flash_digest);
  }
  return BLISP_ERR_VERIFY_FAILED;
}
