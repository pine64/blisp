// SPDX-License-Identifier: MIT
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "blisp_context.h"
#include "blisp_easy.h"
#include "blisp_protocol.h"
#include "blisp_util.h"

// Keep each request within both rx_buffer and the SDK boot2_isp read limit.
#define FLASH_READ_MAX_BYTES 4096
// Requests are not split below one flash page.
#define FLASH_READ_MIN_RETRY_BYTES 256

// Request payload: u32 start address, u32 length, both little endian.
#define FLASH_READ_LENGTH_OFFSET 4
#define FLASH_READ_REQUEST_BYTES 8

static uint32_t limit_read_size(uint32_t size) {
  return size < FLASH_READ_MAX_BYTES ? size : FLASH_READ_MAX_BYTES;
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

// Repeats a failed request with half the size, as short replies are less likely
// to be cut off.
static blisp_return_t read_chunk(struct blisp_device* device,
                                 uint32_t address,
                                 uint8_t* chunk,
                                 uint32_t max_size,
                                 uint64_t deadline_ms,
                                 uint32_t* bytes_read) {
  uint32_t request_size = limit_read_size(max_size);
  for (int attempt = 1;; attempt++) {
    if (blisp_is_cancelled()) {
      return BLISP_ERR_CANCELLED;
    }
    // A chip that returns a few bytes per request would take hours.
    if (blisp_is_past_deadline(deadline_ms)) {
      blisp_dlog("Reading flash at 0x%08" PRIX32 " takes too long", address);
      return BLISP_ERR_TIMEOUT;
    }
    blisp_return_t ret = blisp_device_flash_read(device, address, chunk,
                                                 request_size, bytes_read);
    if (ret == BLISP_OK && *bytes_read == 0) {
      blisp_dlog("Chip returned no data");
      ret = BLISP_ERR_INVALID_RESPONSE;
    }
    if (ret == BLISP_OK) {
      return BLISP_OK;
    }
    blisp_dlog("Attempt %d/%d to read %" PRIu32
               " bytes of flash at 0x%08" PRIX32 " failed, ret: %d",
               attempt, BLISP_BLOCK_MAX_ATTEMPTS, request_size, address, ret);
    if (!blisp_is_retryable(ret) || attempt == BLISP_BLOCK_MAX_ATTEMPTS) {
      return ret;
    }
    blisp_return_t recovery = blisp_recover(device);
    if (recovery != BLISP_OK) {
      return recovery;
    }
    if (request_size > FLASH_READ_MIN_RETRY_BYTES) {
      request_size /= 2;
    }
  }
}

static blisp_return_t read_block(struct blisp_device* device,
                                 uint32_t address,
                                 uint8_t* block,
                                 uint32_t block_size,
                                 uint32_t stored_size,
                                 const struct blisp_progress* progress) {
  uint32_t received_size = 0;
  uint64_t deadline_ms = blisp_transfer_deadline_ms(device, block_size);
  while (received_size < block_size) {
    uint32_t bytes_read;
    blisp_return_t ret =
        read_chunk(device, address + received_size, block + received_size,
                   block_size - received_size, deadline_ms, &bytes_read);
    if (ret != BLISP_OK) {
      return ret;
    }
    // bflb_eflash_loader_cmd_read_flash may shorten the reply.
    received_size += bytes_read;
    blisp_update_progress(progress, stored_size + received_size);
  }
  return BLISP_OK;
}

static blisp_return_t read_verified_block(
    struct blisp_device* device,
    uint32_t address,
    uint8_t* block,
    uint32_t block_size,
    uint32_t stored_size,
    const struct blisp_progress* progress) {
  blisp_return_t ret = BLISP_OK;
  for (int attempt = 1; attempt <= BLISP_BLOCK_MAX_ATTEMPTS; attempt++) {
    ret = read_block(device, address, block, block_size, stored_size, progress);
    if (ret == BLISP_OK) {
      ret = blisp_check_cancelled();
    }
    // read_chunk has already repeated what it could.
    if (ret != BLISP_OK) {
      return ret;
    }
    if (device->chip->xip_sha256_available) {
      ret = blisp_easy_flash_verify(device, block, address, block_size);
    }
    if (ret == BLISP_OK) {
      return BLISP_OK;
    }
    if (!blisp_is_retryable(ret)) {
      return ret;
    }
    blisp_dlog("Attempt %d/%d to verify %" PRIu32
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

int32_t blisp_easy_flash_read_callback(
    struct blisp_device* device,
    uint32_t flash_location,
    uint32_t data_size,
    blisp_data_callback on_data,
    void* user_data,
    blisp_easy_progress_callback progress_callback) {
  if (!on_data || blisp_check_flash_range(device, flash_location, data_size)) {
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
  const struct blisp_progress progress = {.callback = progress_callback,
                                          .stage = BLISP_STAGE_READ,
                                          .total_bytes = data_size};
  blisp_update_progress(&progress, 0);
  while (stored_size < data_size) {
    uint32_t address = flash_location + stored_size;
    uint32_t block_size = data_size - stored_size;
    if (block_size > BLISP_FLASH_BLOCK_BYTES) {
      block_size = BLISP_FLASH_BLOCK_BYTES;
    }
    ret = read_verified_block(device, address, block, block_size, stored_size,
                              &progress);
    if (ret != BLISP_OK) {
      break;
    }
    if (!on_data(user_data, block, block_size)) {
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

static bool write_to_file(void* user_data,
                          const uint8_t* data,
                          uint32_t size_bytes) {
  return fwrite(data, 1, size_bytes, (FILE*)user_data) == size_bytes;
}

int32_t blisp_easy_flash_read(struct blisp_device* device,
                              FILE* output,
                              uint32_t flash_location,
                              uint32_t data_size,
                              blisp_easy_progress_callback progress_callback) {
  if (!output) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  return blisp_easy_flash_read_callback(device, flash_location, data_size,
                                        write_to_file, output,
                                        progress_callback);
}
