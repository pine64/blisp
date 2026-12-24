// SPDX-License-Identifier: MIT
#include <inttypes.h>
#include <stdbool.h>

#include "blisp_easy.h"
#include "blisp_protocol.h"
#include "blisp_util.h"

static uint32_t min_u32(uint32_t a, uint32_t b) {
  return a < b ? a : b;
}

static uint32_t size_to_boundary(uint32_t address, uint32_t unit) {
  return unit - address % unit;
}

static blisp_return_t erase_and_write(struct blisp_device* device,
                                      const uint8_t* data,
                                      uint32_t address,
                                      uint32_t size,
                                      blisp_easy_progress_callback callback) {
  blisp_return_t ret =
      blisp_device_flash_erase(device, address, address + size - 1);
  if (ret != BLISP_OK) {
    blisp_dlog("Failed to erase %" PRIu32 " bytes of flash at 0x%08" PRIX32
               ", ret: %d",
               size, address, ret);
    return ret;
  }
  struct blisp_easy_transport transport =
      blisp_easy_transport_new_from_memory((void*)data, size);
  return (blisp_return_t)blisp_easy_flash_write(device, &transport, address,
                                                size, callback);
}

// Check each sector before erasing it: only the ACK may have been lost.
static blisp_return_t repair_block(struct blisp_device* device,
                                   const uint8_t* data,
                                   uint32_t address,
                                   uint32_t size) {
  uint32_t checked_size = 0;
  while (checked_size < size) {
    uint32_t sector_address = address + checked_size;
    const uint8_t* sector_data = data + checked_size;
    uint32_t sector_size = min_u32(
        size_to_boundary(sector_address, device->sector_size_bytes),
        size - checked_size);
    blisp_return_t ret = blisp_compare_flash(
        device, sector_data, sector_address, sector_size, false);
    if (ret == BLISP_ERR_VERIFY_FAILED) {
      blisp_dlog("Writing the flash sector at 0x%08" PRIX32 " again",
                 sector_address);
      ret = erase_and_write(device, sector_data, sector_address, sector_size,
                            NULL);
    }
    if (ret != BLISP_OK) {
      return ret;
    }
    checked_size += sector_size;
  }
  return BLISP_OK;
}

static blisp_return_t program_block(struct blisp_device* device,
                                    const uint8_t* data,
                                    uint32_t address,
                                    uint32_t size) {
  blisp_return_t ret = BLISP_OK;
  for (int attempt = 1; attempt <= BLISP_BLOCK_MAX_ATTEMPTS; attempt++) {
    ret = attempt == 1 ? erase_and_write(device, data, address, size, NULL)
                       : repair_block(device, data, address, size);
    if (ret == BLISP_OK) {
      ret = blisp_easy_flash_verify(device, data, address, size);
    }
    if (ret == BLISP_OK) {
      return BLISP_OK;
    }
    blisp_dlog("Attempt %d/%d to write %" PRIu32
               " bytes of flash at 0x%08" PRIX32 " failed, ret: %d",
               attempt, BLISP_BLOCK_MAX_ATTEMPTS, size, address, ret);
    if (attempt < BLISP_BLOCK_MAX_ATTEMPTS) {
      blisp_return_t recovery = blisp_recover(device);
      if (recovery != BLISP_OK) {
        return recovery;
      }
    }
  }
  return ret;
}

blisp_return_t blisp_easy_flash_program(
    struct blisp_device* device,
    const uint8_t* data,
    uint32_t flash_location,
    uint32_t data_size,
    blisp_easy_progress_callback progress_callback) {
  if (!data || blisp_check_flash_range(device, flash_location, data_size)) {
    return BLISP_ERR_INVALID_COMMAND;
  }

  bool can_repair = device->sector_size_bytes == BLISP_SECTOR_SIZE_BYTES &&
                    device->page_size_bytes == BLISP_PAGE_SIZE_BYTES;
  if (device->chip->xip_sha256_available && !can_repair) {
    blisp_dlog("Sector repair disabled: %u byte sectors, %u byte pages",
               device->sector_size_bytes, device->page_size_bytes);
  }
  if (!device->chip->xip_sha256_available || !can_repair) {
    blisp_return_t ret = erase_and_write(device, data, flash_location,
                                         data_size, progress_callback);
    if (ret != BLISP_OK) {
      return ret;
    }
    if (device->chip->xip_sha256_available) {
      return blisp_easy_flash_verify(device, data, flash_location, data_size);
    }
    return blisp_device_program_check(device);
  }

  uint32_t written_size = 0;
  while (written_size < data_size) {
    if (progress_callback != NULL) {
      progress_callback(written_size, data_size);
    }
    // Align subsequent erases so they cannot overlap a verified sector.
    uint32_t address = flash_location + written_size;
    uint32_t block_size = min_u32(
        size_to_boundary(address, BLISP_FLASH_BLOCK_BYTES),
        data_size - written_size);
    blisp_return_t ret =
        program_block(device, data + written_size, address, block_size);
    if (ret != BLISP_OK) {
      return ret;
    }
    written_size += block_size;
  }
  if (progress_callback != NULL) {
    progress_callback(written_size, data_size);
  }
  return BLISP_OK;
}
