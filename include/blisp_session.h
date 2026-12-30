// SPDX-License-Identifier: MIT
#ifndef BLISP_SESSION_H
#define BLISP_SESSION_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "blisp.h"
#include "blisp_callbacks.h"
#include "blisp_firmware.h"

#ifdef __cplusplus
extern "C" {
#endif

/**
 * One connection to a chip: open, prepare, run operations, _then_ close.
 * blisp has process-wide shared state for now, so only one session may be used
 * at a time.
 *
 * Do not leave a session idle: the BL808 ROM can stop accepting commands after
 * about two seconds. You want to connect; do work and leave if you can.
 */
struct blisp_session;

struct blisp_session_options {
  enum blisp_chip_type chip;
  // NULL opens the first USB bootloader (FFFF:FFFF).
  const char* port_name;
  // Zero selects BLISP_DEFAULT_BAUDRATE on native USB ISP only.
  uint32_t baud_rate;
  struct blisp_callbacks callbacks;  // Copied by blisp_session_open
};

// BL808 and BL606P only. A config file and `allow_default` are mutually
// exclusive.
struct blisp_flash_options {
  const char* config_name;     // Identifies the config in messages, or NULL
  const uint8_t* config_data;  // Flash Cube config file contents, or NULL
  size_t config_size_bytes;
  bool allow_default;  // Accept default settings for an unknown flash ID
};

struct blisp_session_info {
  uint8_t boot_rom_version[4];
  // False when a running flash loader hides the ROM version.
  bool boot_rom_version_known;
  uint8_t chip_id[8];
  uint8_t chip_id_size_bytes;  // Zero if the chip did not report an ID
  uint8_t jedec_id[BLISP_JEDEC_ID_SIZE];
  bool jedec_id_known;
  uint32_t capacity_bytes;  // Zero if unknown
  uint32_t sector_size_bytes;
};

// On failure `*session` is NULL.
blisp_return_t blisp_session_open(const struct blisp_session_options* options,
                                  struct blisp_session** session);

/**
 * Handshake, load the flash loader if the chip needs one, and identify the
 * flash. Every function below except close and get_error_code requires this.
 * `flash_options` may be NULL for the defaults.
 */
blisp_return_t blisp_session_prepare(
    struct blisp_session* session,
    const struct blisp_flash_options* flash_options);

blisp_return_t blisp_session_get_info(const struct blisp_session* session,
                                      struct blisp_session_info* info);

/**
 * `*verified` reports whether the chip's SHA-256 of the flash matched the
 * data. It is set only on success. False means the chip cannot hash its flash.
 *
 * If `on_data` returns false, the result is BLISP_EASY_ERR_TRANSPORT_ERROR.
 */
blisp_return_t blisp_session_read(struct blisp_session* session,
                                  uint32_t address,
                                  uint32_t length_bytes,
                                  blisp_data_callback on_data,
                                  void* on_data_user_data,
                                  bool* verified);

// Erases every sector that intersects the range, then writes `data`.
blisp_return_t blisp_session_write(struct blisp_session* session,
                                   uint32_t address,
                                   const uint8_t* data,
                                   uint32_t length_bytes,
                                   bool* verified);

// `firmware` must have been loaded for the session's chip. Both ranges are
// checked before anything is erased.
blisp_return_t blisp_session_write_firmware(
    struct blisp_session* session,
    const struct blisp_firmware* firmware,
    bool* verified);

// Erases every sector that intersects the range.
blisp_return_t blisp_session_erase_range(struct blisp_session* session,
                                         uint32_t address,
                                         uint32_t length_bytes);
blisp_return_t blisp_session_erase_chip(struct blisp_session* session);
// Success ends the prepared state, as the chip leaves its flash loader.
blisp_return_t blisp_session_reset(struct blisp_session* session);

// The code from the chip's last error reply, or zero if it sent none.
uint16_t blisp_session_get_error_code(const struct blisp_session* session);

// Closes the port and frees the session. Accepts NULL.
void blisp_session_close(struct blisp_session* session);

struct blisp_port_info {
  char* name;         // Pass to blisp_session_open
  char* description;  // NULL if the OS has none
  bool has_usb_ids;
  uint16_t usb_vendor_id;
  uint16_t usb_product_id;
};

// Release a successful result with blisp_free_ports.
blisp_return_t blisp_list_ports(struct blisp_port_info** ports, size_t* count);
void blisp_free_ports(struct blisp_port_info* ports, size_t count);

#ifdef __cplusplus
}
#endif

#endif  // BLISP_SESSION_H
