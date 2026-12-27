// SPDX-License-Identifier: MIT
#ifndef BLISP_PROTOCOL_H
#define BLISP_PROTOCOL_H

#include <stdbool.h>
#include <stdint.h>
#include "blisp.h"

// Geometry supported by the BL808 sector repair algorithm.
#define BLISP_SECTOR_SIZE_BYTES (4 * 1024)
#define BLISP_PAGE_SIZE_BYTES 256
// Verify in 64 KiB blocks to bound retries on noisy links.
#define BLISP_FLASH_BLOCK_BYTES (64 * 1024)
#define BLISP_BLOCK_MAX_ATTEMPTS 5

// Command IDs: Bouffalo SDK examples/boot2_isp/bflb_eflash_loader_cmds.h.
enum blisp_command {
  BLISP_CMD_GET_BOOTINFO = 0x10,
  BLISP_CMD_CLK_SET = 0x22,
  BLISP_CMD_FLASH_ERASE = 0x30,
  BLISP_CMD_FLASH_WRITE = 0x31,
  BLISP_CMD_FLASH_READ = 0x32,
  BLISP_CMD_FLASH_READ_JEDECID = 0x36,
  BLISP_CMD_FLASH_SET_PARA = 0x3B,
  BLISP_CMD_FLASH_CHIPERASE = 0x3C,
  BLISP_CMD_FLASH_XIP_READSHA = 0x3E,
  BLISP_CMD_XIP_READ_START = 0x60,
  BLISP_CMD_XIP_READ_FINISH = 0x61,
};

// ISP payloads use little-endian words at potentially unaligned offsets.
static inline void blisp_store_u32_le(uint8_t* destination, uint32_t value) {
  destination[0] = (uint8_t)(value & 0xFF);
  destination[1] = (uint8_t)((value >> 8) & 0xFF);
  destination[2] = (uint8_t)((value >> 16) & 0xFF);
  destination[3] = (uint8_t)((value >> 24) & 0xFF);
}

blisp_return_t blisp_send_command(struct blisp_device* device,
                                  uint8_t command,
                                  void* payload,
                                  uint16_t payload_size,
                                  bool add_checksum);

/**
 * Wait up to `device->serial_timeout` ms for a status. Return BLISP_OK for
 * an ACK or, if `expect_payload` is set, the byte count in `device->rx_buffer`.
 *
 * BLISP_ERR_PENDING means read another status without resending the command.
 * BLISP_ERR_CHIP_ERR leaves the target error code in `device->error_code`.
 * BLISP_ERR_NO_RESPONSE indicates a missing or unrecognised status.
 * BLISP_ERR_INVALID_RESPONSE indicates a truncated or oversized reply.
 */
int blisp_receive_response(struct blisp_device* device,
                            bool expect_payload);

/**
 * Override the status timeout for this response only, in milliseconds.
 */
int blisp_receive_response_timeout(struct blisp_device* device,
                                    bool expect_payload,
                                    uint32_t timeout_ms);

/**
 * Drain stale input until the port is idle or the byte limit is reached.
 */
void blisp_discard_input(struct blisp_device* device);

// Drain stale bytes and, on BL808, confirm command mode and XIP exit.
blisp_return_t blisp_recover(struct blisp_device* device);

// Sector repair checks for mismatches without logging each digest.
blisp_return_t blisp_compare_flash(struct blisp_device* device,
                                   const uint8_t* data, uint32_t address,
                                   uint32_t size, bool report_mismatch);

#endif  // BLISP_PROTOCOL_H
