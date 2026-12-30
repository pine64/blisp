// SPDX-License-Identifier: MIT
#ifndef _LIBBLISP_H
#define _LIBBLISP_H

#include <stdint.h>
#include "blisp_chip.h"
#include "error_codes.h"

#ifdef __cplusplus
extern "C" {
#endif

struct blisp_segment_header {
  uint32_t dest_addr;
  uint32_t length;
  uint32_t reserved;
  uint32_t crc32;
};

struct blisp_device {
  struct blisp_chip* chip;
  void* serial_port;
  uint32_t serial_timeout; // in ms
  bool is_usb;
  uint32_t current_baud_rate;
  uint8_t rx_buffer[5000];
  uint8_t tx_buffer[5000];
  uint16_t error_code;
  uint32_t sector_size_bytes;
  uint16_t page_size_bytes;
  uint16_t sector_erase_ms;
  uint32_t chip_erase_ms;
  // Exclusive address limit: 2^32 before a JEDEC capacity is available.
  uint64_t flash_limit_bytes;
  // Whether a BL808 or BL606P runs boot2 from flash. Set by the session API.
  bool is_boot2;
};

struct blisp_boot_info {
  uint8_t boot_rom_version[4];
  uint8_t chip_id[8];  // Only BL70x uses the last two bytes
  // Raw ef_sw_usage_0 word, zero if absent. See boot_efuse_sw_cfg0_t in
  // the SDK boot2_isp port for each chip.
  uint32_t sw_usage_0;
};

blisp_return_t blisp_device_init(struct blisp_device* device, struct blisp_chip* chip);
#define BLISP_DEFAULT_BAUDRATE 460800
// A baud rate of zero selects the default on native USB ISP only.
blisp_return_t blisp_device_open(struct blisp_device* device, const char* port_name,
                                 uint32_t baudrate);
blisp_return_t blisp_device_handshake(struct blisp_device* device, bool in_ef_loader);
blisp_return_t blisp_device_get_boot_info(struct blisp_device* device,
                                          struct blisp_boot_info* boot_info);
blisp_return_t blisp_device_load_boot_header(struct blisp_device* device,
                                             uint8_t* boot_header);

blisp_return_t blisp_device_load_segment_header(
    struct blisp_device* device,
    struct blisp_segment_header* segment_header);
blisp_return_t blisp_device_load_segment_data(struct blisp_device* device,
                                              uint8_t* segment_data,
                                              uint32_t segment_data_length);
blisp_return_t blisp_device_write_memory(struct blisp_device* device,
                                         uint32_t address,
                                         uint32_t value,
                                         bool wait_for_res);
blisp_return_t blisp_device_check_image(struct blisp_device* device);
blisp_return_t blisp_device_run_image(struct blisp_device* device);
#define BLISP_JEDEC_ID_SIZE 3
// Read the JEDEC ID and update the address limit for known capacity codes.
// A blank ID returns BLISP_ERR_DEVICE_NOT_FOUND.
blisp_return_t blisp_device_read_jedec_id(
    struct blisp_device* device,
    uint8_t jedec_id[BLISP_JEDEC_ID_SIZE]);

// Reject empty ranges and addresses outside the flash before starting I/O.
blisp_return_t blisp_check_flash_range(const struct blisp_device* device,
                                       uint32_t address,
                                       uint64_t size_bytes);

blisp_return_t blisp_device_flash_erase(struct blisp_device* device,
                                        uint32_t start_address,
                                        uint32_t end_address);
blisp_return_t blisp_device_chip_erase(struct blisp_device* device);
blisp_return_t blisp_device_flash_write(struct blisp_device* device,
                                        uint32_t start_address,
                                        uint8_t* payload,
                                        uint32_t payload_size);

/**
 * Read one flash packet at byte offset `start_address` into `buffer`.
 * On success, advance by `*bytes_read`, not `buffer_size`: both blisp and
 * the loader may limit the transfer.
 */
blisp_return_t blisp_device_flash_read(struct blisp_device* device,
                                       uint32_t start_address,
                                       uint8_t* buffer,
                                       uint32_t buffer_size,
                                       uint32_t* bytes_read);

#define BLISP_SHA256_SIZE 32
/**
 * Request the XIP SHA-256 digest of `length` bytes at flash offset
 * `start_address`. Returns BLISP_ERR_NOT_IMPLEMENTED if unsupported.
 */
blisp_return_t blisp_device_flash_xip_sha256(struct blisp_device* device,
                                             uint32_t start_address,
                                             uint32_t length,
                                             uint8_t digest[BLISP_SHA256_SIZE]);

/**
 * Check the loader's write status since the last erase. BLISP_OK does not
 * verify flash contents; use blisp_easy_flash_verify for that.
 */
blisp_return_t blisp_device_program_check(struct blisp_device* device);
// Reset may interrupt the reply. A complete NACK returns BLISP_ERR_CHIP_ERR.
// On BL808 this first clears a request to stay in the UART boot ROM, and fails
// without resetting if that is not possible.
blisp_return_t blisp_device_reset(struct blisp_device* device);
void blisp_device_close(struct blisp_device* device);

blisp_return_t bl808_load_clock_para(struct blisp_device* device,
                                     bool irq_en, uint32_t baudrate);

#ifdef __cplusplus
}
#endif

#endif
