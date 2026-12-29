// SPDX-License-Identifier: MIT
#ifndef BLISP_PROTOCOL_H
#define BLISP_PROTOCOL_H

#include <stdbool.h>
#include <stdint.h>
#include "blisp.h"
#include "blisp_callbacks.h"
#include "blisp_easy.h"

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
  BLISP_CMD_MEM_READ = 0x51,
  BLISP_CMD_XIP_READ_START = 0x60,
  BLISP_CMD_XIP_READ_FINISH = 0x61,
};

// ISP payloads use little-endian words at potentially unaligned offsets.
static inline uint32_t blisp_load_u32_le(const uint8_t* source) {
  return (uint32_t)source[0] | (uint32_t)source[1] << 8 |
         (uint32_t)source[2] << 16 | (uint32_t)source[3] << 24;
}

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

// Drain stale bytes and, on BL808, confirm command mode and XIP exit. Returns
// BLISP_ERR_CANCELLED without touching the chip again once cancelled.
blisp_return_t blisp_recover(struct blisp_device* device);

// Sector repair checks for mismatches without logging each digest.
blisp_return_t blisp_compare_flash(struct blisp_device* device,
                                   const uint8_t* data, uint32_t address,
                                   uint32_t size, bool report_mismatch);

// Milliseconds from an arbitrary start, unaffected by wall clock changes.
uint64_t blisp_monotonic_ms(void);

// Latest blisp_monotonic_ms value for transferring `size_bytes` of flash data,
// allowing for a slow link and very small replies.
uint64_t blisp_transfer_deadline_ms(const struct blisp_device* device,
                                    uint32_t size_bytes);
bool blisp_is_past_deadline(uint64_t deadline_ms);

// Whether BL808 or BL606P boot info came from boot2 in flash, not the ROM.
bool blisp_is_boot2_info(const struct blisp_chip* chip,
                         const struct blisp_boot_info* boot_info);

// BLISP_ERR_CANCELLED once the active callbacks ask to stop, else BLISP_OK.
blisp_return_t blisp_check_cancelled(void);

// Repeating a cancelled or timed-out command would defeat the limit.
static inline bool blisp_is_retryable(blisp_return_t error) {
  return error != BLISP_ERR_CANCELLED && error != BLISP_ERR_TIMEOUT;
}

// Reports to both a caller's progress callback and the active callbacks.
struct blisp_progress {
  blisp_easy_progress_callback callback;  // May be NULL
  blisp_stage_t stage;
  uint32_t total_bytes;
};

// Reports progress to the caller's callback and the active callbacks.
// Does nothing if `progress` is NULL.
void blisp_update_progress(const struct blisp_progress* progress,
                           uint32_t done_bytes);

// Erases and programs flash using blisp_easy_flash_program's behavior.
// Reports progress using the supplied `stage`.
blisp_return_t blisp_program_flash(struct blisp_device* device,
                                   const uint8_t* data,
                                   uint32_t address,
                                   uint32_t size_bytes,
                                   blisp_stage_t stage,
                                   blisp_easy_progress_callback callback);

// Writes to previously erased flash using blisp_easy_flash_write's behavior.
// Uses the supplied `progress` settings to control progress reporting.
int32_t blisp_write_erased_flash(struct blisp_device* device,
                                 struct blisp_easy_transport* transport,
                                 uint32_t address,
                                 uint32_t size_bytes,
                                 const struct blisp_progress* progress);

#endif  // BLISP_PROTOCOL_H
