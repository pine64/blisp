// SPDX-License-Identifier: MIT
#ifndef BLISP_PROTOCOL_H
#define BLISP_PROTOCOL_H

#include <stdbool.h>
#include <stdint.h>
#include "blisp.h"

// Command IDs: Bouffalo SDK examples/boot2_isp/bflb_eflash_loader_cmds.h.
enum blisp_command {
  BLISP_CMD_CLK_SET = 0x22,
  BLISP_CMD_FLASH_ERASE = 0x30,
  BLISP_CMD_FLASH_READ = 0x32,
  BLISP_CMD_FLASH_READ_JEDECID = 0x36,
  BLISP_CMD_FLASH_SET_PARA = 0x3B,
  BLISP_CMD_FLASH_CHIPERASE = 0x3C,
  BLISP_CMD_FLASH_XIP_READSHA = 0x3E,
  BLISP_CMD_XIP_READ_START = 0x60,
  BLISP_CMD_XIP_READ_FINISH = 0x61,
};

blisp_return_t blisp_send_command(struct blisp_device* device,
                                  uint8_t command,
                                  void* payload,
                                  uint16_t payload_size,
                                  bool add_checksum);

/**
 * Receives one response, waiting up to device->serial_timeout for its status.
 *
 * Returns BLISP_OK, or with `expect_payload` the payload length in bytes, with
 * the payload stored at the start of device->rx_buffer. Errors:
 *  - BLISP_ERR_PENDING: the chip is still busy, call again for the result
 *  - BLISP_ERR_CHIP_ERR: the chip's error code is in device->error_code
 *  - BLISP_ERR_NO_RESPONSE: no recognisable status arrived in time
 */
blisp_return_t blisp_receive_response(struct blisp_device* device,
                                      bool expect_payload);

#endif  // BLISP_PROTOCOL_H
