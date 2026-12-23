// SPDX-License-Identifier: MIT
#include <inttypes.h>
#include <stdlib.h>
#include <string.h>

#include "blisp_easy.h"
#include "blisp_protocol.h"
#include "blisp_util.h"

// Keep each request within both rx_buffer and the SDK boot2_isp read limit.
#define FLASH_READ_MAX_BYTES 4096

// Request payload: u32 start address, u32 length, both little endian.
#define FLASH_READ_LENGTH_OFFSET 4
#define FLASH_READ_REQUEST_BYTES 8

static uint32_t limit_read_size(uint32_t size) {
  return size < FLASH_READ_MAX_BYTES ? size : FLASH_READ_MAX_BYTES;
}

static void report_progress(blisp_easy_progress_callback callback,
                            uint32_t current_value,
                            uint32_t max_value) {
  if (callback != NULL) {
    callback(current_value, max_value);
  }
}

blisp_return_t blisp_device_flash_read(struct blisp_device* device,
                                       uint32_t start_address,
                                       uint8_t* buffer,
                                       uint32_t buffer_size,
                                       uint32_t* bytes_read) {
  if (!bytes_read) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  *bytes_read = 0;

  uint32_t requested_size = limit_read_size(buffer_size);
  if (!buffer ||
      blisp_check_flash_range(device, start_address, requested_size)) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  uint8_t request[FLASH_READ_REQUEST_BYTES];
  blisp_store_u32_le(request, start_address);
  blisp_store_u32_le(request + FLASH_READ_LENGTH_OFFSET, requested_size);

  int ret = blisp_send_command(device, BLISP_CMD_FLASH_READ, request,
                               sizeof(request), true);
  if (ret < 0) {
    return ret;
  }
  ret = blisp_receive_response(device, true);
  if (ret < 0) {
    return ret;
  }

  uint32_t received_size = (uint32_t)ret;
  if (received_size > requested_size) {
    blisp_dlog("Chip returned %" PRIu32 " bytes of flash at 0x%08" PRIX32
               ", but only %" PRIu32 " were requested",
               received_size, start_address, requested_size);
    return BLISP_ERR_INVALID_RESPONSE;
  }

  memcpy(buffer, device->rx_buffer, received_size);
  *bytes_read = received_size;
  return BLISP_OK;
}

static blisp_return_t read_block(struct blisp_device* device,
                                 uint32_t address,
                                 uint8_t* block,
                                 uint32_t block_size,
                                 uint32_t progress,
                                 uint32_t data_size,
                                 blisp_easy_progress_callback callback) {
  uint32_t received_size = 0;
  while (received_size < block_size) {
    uint32_t chunk_address = address + received_size;
    uint32_t bytes_read;
    blisp_return_t ret =
        blisp_device_flash_read(device, chunk_address, block + received_size,
                                block_size - received_size, &bytes_read);
    if (ret != BLISP_OK) {
      blisp_dlog("Failed to read flash at 0x%08" PRIX32 ", ret: %d",
                 chunk_address, ret);
      return ret;
    }
    if (bytes_read == 0) {
      blisp_dlog("Chip returned no data for the flash at 0x%08" PRIX32,
                 chunk_address);
      return BLISP_ERR_INVALID_RESPONSE;
    }
    // bflb_eflash_loader_cmd_read_flash may shorten the reply.
    received_size += bytes_read;
    report_progress(callback, progress + received_size, data_size);
  }
  return BLISP_OK;
}

static blisp_return_t read_verified_block(
    struct blisp_device* device,
    uint32_t address,
    uint8_t* block,
    uint32_t block_size,
    uint32_t progress,
    uint32_t data_size,
    blisp_easy_progress_callback callback) {
  blisp_return_t ret = BLISP_OK;
  for (int attempt = 1; attempt <= BLISP_BLOCK_MAX_ATTEMPTS; attempt++) {
    ret = read_block(device, address, block, block_size, progress, data_size,
                     callback);
    if (ret == BLISP_OK && device->chip->xip_sha256_available) {
      ret = blisp_easy_flash_verify(device, block, address, block_size);
    }
    if (ret == BLISP_OK) {
      return BLISP_OK;
    }
    blisp_dlog("Attempt %d/%d to read %" PRIu32
               " bytes of flash at 0x%08" PRIX32 " failed, ret: %d",
               attempt, BLISP_BLOCK_MAX_ATTEMPTS, block_size, address, ret);
    if (attempt < BLISP_BLOCK_MAX_ATTEMPTS) {
      blisp_return_t recovery = blisp_recover(device);
      if (recovery != BLISP_OK) {
        return recovery;
      }
    }
  }
  return ret;
}

int32_t blisp_easy_flash_read(struct blisp_device* device,
                              FILE* output,
                              uint32_t flash_location,
                              uint32_t data_size,
                              blisp_easy_progress_callback progress_callback) {
  if (!output || blisp_check_flash_range(device, flash_location, data_size)) {
    return BLISP_ERR_INVALID_COMMAND;
  }

  uint8_t* block = malloc(BLISP_FLASH_BLOCK_BYTES);
  if (block == NULL) {
    blisp_dlog("Failed to allocate %d bytes to read flash",
               BLISP_FLASH_BLOCK_BYTES);
    return BLISP_ERR_OUT_OF_MEMORY;
  }

  int32_t ret = BLISP_OK;
  uint32_t stored_size = 0;
  report_progress(progress_callback, 0, data_size);
  while (stored_size < data_size) {
    uint32_t address = flash_location + stored_size;
    uint32_t block_size = data_size - stored_size;
    if (block_size > BLISP_FLASH_BLOCK_BYTES) {
      block_size = BLISP_FLASH_BLOCK_BYTES;
    }
    ret = read_verified_block(device, address, block, block_size, stored_size,
                              data_size, progress_callback);
    if (ret != BLISP_OK) {
      break;
    }
    if (fwrite(block, 1, block_size, output) != block_size) {
      blisp_dlog("Failed to store %" PRIu32
                 " bytes read from flash at 0x%08" PRIX32,
                 block_size, address);
      ret = BLISP_EASY_ERR_TRANSPORT_ERROR;
      break;
    }
    stored_size += block_size;
  }
  free(block);
  return ret;
}
