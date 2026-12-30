// SPDX-License-Identifier: MIT
#include <inttypes.h>
#include <stdbool.h>

#include "blisp_context.h"
#include "blisp_easy.h"
#include "blisp_protocol.h"
#include "blisp_util.h"

static uint32_t min_u32(uint32_t a, uint32_t b) {
  return a < b ? a : b;
}

static uint32_t size_to_boundary(uint32_t address, uint32_t unit) {
  return unit - address % unit;
}

static blisp_return_t erase_range(struct blisp_device* device,
                                  uint32_t address,
                                  uint32_t size) {
  if (blisp_is_cancelled()) {
    return BLISP_ERR_CANCELLED;
  }
  blisp_return_t ret =
      blisp_device_flash_erase(device, address, address + size - 1);
  if (ret != BLISP_OK) {
    blisp_dlog("Failed to erase %" PRIu32 " bytes of flash at 0x%08" PRIX32
               ", ret: %d",
               size, address, ret);
  }
  return ret;
}

static blisp_return_t write_range(struct blisp_device* device,
                                  const uint8_t* data,
                                  uint32_t address,
                                  uint32_t size,
                                  const struct blisp_progress* progress) {
  struct blisp_easy_transport transport =
      blisp_easy_transport_new_from_memory((void*)data, size);
  return (blisp_return_t)blisp_write_erased_flash(device, &transport, address,
                                                  size, progress);
}

// Check each sector before erasing it: only the ACK may have been lost.
static blisp_return_t repair_block(struct blisp_device* device,
                                   const uint8_t* data,
                                   uint32_t address,
                                   uint32_t size) {
  uint32_t checked_size = 0;
  while (checked_size < size) {
    if (blisp_is_cancelled()) {
      return BLISP_ERR_CANCELLED;
    }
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
      ret = erase_range(device, sector_address, sector_size);
      if (ret == BLISP_OK) {
        ret = write_range(device, sector_data, sector_address, sector_size,
                          NULL);
      }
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
                                    uint32_t size,
                                    const struct blisp_progress* progress,
                                    uint32_t written_size) {
  blisp_return_t ret = BLISP_OK;
  for (int attempt = 1; attempt <= BLISP_BLOCK_MAX_ATTEMPTS; attempt++) {
    if (attempt == 1) {
      blisp_update_progress(progress, written_size);
      ret = erase_range(device, address, size);
      // The erase reported its own stage, so make the write current again.
      blisp_report_progress(progress->stage, written_size,
                            progress->total_bytes);
      if (ret == BLISP_OK) {
        ret = write_range(device, data, address, size, NULL);
      }
    } else {
      ret = repair_block(device, data, address, size);
    }
    if (ret == BLISP_OK) {
      ret = blisp_check_cancelled();
    }
    if (ret == BLISP_OK) {
      ret = blisp_easy_flash_verify(device, data, address, size);
    }
    if (ret == BLISP_OK) {
      return BLISP_OK;
    }
    if (!blisp_is_retryable(ret)) {
      return ret;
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
  return blisp_program_flash(device, data, flash_location, data_size,
                             BLISP_STAGE_WRITE, progress_callback);
}

blisp_return_t blisp_program_flash(struct blisp_device* device,
                                   const uint8_t* data,
                                   uint32_t flash_location,
                                   uint32_t data_size,
                                   blisp_stage_t stage,
                                   blisp_easy_progress_callback callback) {
  if (!data || blisp_check_flash_range(device, flash_location, data_size)) {
    return BLISP_ERR_INVALID_COMMAND;
  }

  const struct blisp_progress progress = {
      .callback = callback, .stage = stage, .total_bytes = data_size};
  bool can_repair = device->sector_size_bytes == BLISP_SECTOR_SIZE_BYTES &&
                    device->page_size_bytes == BLISP_PAGE_SIZE_BYTES;
  if (device->chip->xip_sha256_available && !can_repair) {
    blisp_dlog("Sector repair disabled: %u byte sectors, %u byte pages",
               device->sector_size_bytes, device->page_size_bytes);
  }
  if (!device->chip->xip_sha256_available || !can_repair) {
    blisp_return_t ret = erase_range(device, flash_location, data_size);
    if (ret == BLISP_OK) {
      ret = write_range(device, data, flash_location, data_size, &progress);
    }
    if (ret == BLISP_OK) {
      ret = blisp_check_cancelled();
    }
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
    // Align subsequent erases so they cannot overlap a verified sector.
    uint32_t address = flash_location + written_size;
    uint32_t block_size = min_u32(
        size_to_boundary(address, BLISP_FLASH_BLOCK_BYTES),
        data_size - written_size);
    blisp_return_t ret =
        program_block(device, data + written_size, address, block_size,
                      &progress, written_size);
    if (ret != BLISP_OK) {
      return ret;
    }
    written_size += block_size;
  }
  blisp_update_progress(&progress, written_size);
  return BLISP_OK;
}
