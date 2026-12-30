// SPDX-License-Identifier: MIT
#include <blisp.h>
#include <blisp_util.h>
#include <inttypes.h>
#include <libserialport.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <blisp_struct.h>
#include "blisp_context.h"
#include "blisp_protocol.h"

// BL808 ROM 1.0.8.8 stopped accepting commands after ~2 s idle at 1 Mbaud.
#define RESPONSE_TIMEOUT_MS 1000
#define BL808_COMMAND_IDLE_MS 2000
#define BL808_COMMAND_IDLE_MARGIN_MS 300
#define BL808_PROBE_TIMEOUT_MS 300
#define BL808_RECOVER_MAX_ATTEMPTS 3
// Probes that keep the connection, before the slower sync.
#define BL808_RECOVER_MAX_PROBES 3
// A BL606P's boot2 sent nothing for up to 1.4 s over USB, then all its replies.
#define BOOT2_RECOVER_MAX_PROBES 12
// Flash Cube chips/bl808/eflash_loader/eflash_loader_cfg.conf: erase_time_out.
#define BL808_ERASE_MAX_TIMEOUT_MS (100 * 1000)
#define MIN_SECTOR_TIMEOUT_MS 1000
#define MIN_CHIP_TIMEOUT_MS (250 * 1000)
// Flash Cube chips/bl602/eflash_loader/eflash_loader_cfg.conf: erase_time_out.
#define MIN_ERASE_DEADLINE_MS (15 * 1000)
// Smallest flash data reply budgeted for: one 256 byte flash page.
#define MIN_TRANSFER_CHUNK_BYTES 256
// Longest wait before noticing a cancellation.
#define CANCEL_POLL_MS 100
#define HANDSHAKE_REPLY_BYTES 20
#define COMMAND_HEADER_BYTES 4
#define FLASH_ADDRESS_BYTES 4

// BL808 SDK bl808_hbn.h and hbn_reg.h: HBN_RSV2 keeps its value across a system
// reset. If its top byte is HBN_RELEASE_CORE_FLAG, HBN_HAND_OFF_SEL tells the
// ROM where to boot from: 0 follows the boot pin and 1 forces UART (see
// hal_reboot_config in the SDK's boot2_isp port).
#define BL808_HBN_RSV2_ADDRESS 0x2000F108
#define BL808_RELEASE_CORE_MASK (UINT32_C(0xFF) << 24)
#define BL808_RELEASE_CORE_FLAG (UINT32_C(0x48) << 24)
#define BL808_HAND_OFF_MASK (UINT32_C(3) << 22)
#define BL808_HAND_OFF_UART (UINT32_C(1) << 22)

// Allow the PLL to settle. Flash Cube User Guide §5 shows a similar delay.
#define BL808_CLOCK_SETTLE_MS 120

// USB and host scheduling margin in addition to UART transfer time.
#define PAYLOAD_LATENCY_MS 100
// 8N1 framing: start bit, 8 data bits and stop bit.
#define UART_BITS_PER_BYTE 10

// Stop draining after this many milliseconds without input.
#define INPUT_QUIET_MS 50
// Bound the drain if application logs keep arriving.
#define DISCARD_MAX_BYTES (64 * 1024)

// Boot info offsets exclude the status and length fields.
#define BOOT_INFO_SW_USAGE_0_OFFSET 8
#define BOOT_INFO_CHIP_ID_OFFSET 12
#define BOOT_INFO_CHIP_ID_SIZE 6
// boot2 sends this fixed chip ID: otp_cfg in SDK examples/boot2_isp
// bflb_eflash_loader_cmds.c. A BL606P running boot2 over USB sent the same.
static const uint8_t boot2_chip_id[BOOT_INFO_CHIP_ID_SIZE] = {
    0x0D, 0xD2, 0x1D, 0xCF, 0x0E, 0xB4};
#define BOOT_INFO_BL70X_CHIP_ID_OFFSET 16
#define BOOT_INFO_BL70X_CHIP_ID_SIZE 8

static void drain(struct sp_port* port) {
#if defined(__APPLE__) || defined(__FreeBSD__)
  sp_drain(port);
#else
  (void)port;  // unused
#endif
}

blisp_return_t blisp_device_init(struct blisp_device* device,
                                 struct blisp_chip* chip) {
  device->chip = chip;
  device->is_usb = false;
  device->is_boot2 = false;
  device->flash_limit_bytes = UINT64_C(1) << 32;
  device->sector_erase_ms = 0;
  device->chip_erase_ms = 0;
  device->current_baud_rate = BLISP_DEFAULT_BAUDRATE;
  device->sector_size_bytes = BLISP_SECTOR_SIZE_BYTES;
  device->page_size_bytes = BLISP_PAGE_SIZE_BYTES;
  fill_crcs(&bl808_header);

  device->serial_timeout = RESPONSE_TIMEOUT_MS;

  return BLISP_OK;
}

blisp_return_t blisp_device_open(struct blisp_device* device,
                                 const char* port_name,
                                 uint32_t baudrate) {
  enum sp_return ret;
  struct sp_port* serial_port = NULL;

  if (port_name != NULL) {
    ret = sp_get_port_by_name(port_name, &serial_port);
    if (ret != SP_OK) {
      blisp_dlog("Couldn't open device, err: %d", ret);
      return BLISP_ERR_CANT_OPEN_DEVICE;
    }
  } else {
    if (!device->chip->usb_isp_available) {
      return BLISP_ERR_NO_AUTO_FIND_AVAILABLE;
    }
    struct sp_port** port_list;
    ret = sp_list_ports(&port_list);
    if (ret != SP_OK) {
      blisp_dlog("Couldn't list ports, err: %d", ret);
      return BLISP_ERR_DEVICE_NOT_FOUND;
    }
    for (int i = 0; port_list[i] != NULL; i++) {
      struct sp_port* port = port_list[i];

      int vid, pid;
      if (sp_get_port_usb_vid_pid(port, &vid, &pid) == SP_OK && vid == 0xFFFF &&
          pid == 0xFFFF) {
        ret = sp_get_port_by_name(sp_get_port_name(port), &serial_port);
        if (ret != SP_OK) {
          blisp_dlog("Couldn't open device, err: %d", ret);
          sp_free_port_list(port_list);
          return BLISP_ERR_CANT_OPEN_DEVICE;
        }
        break;
      }
    }
    sp_free_port_list(port_list);
    if (serial_port == NULL) {
      return BLISP_ERR_DEVICE_NOT_FOUND;
    }
  }

  int vid, pid;
  device->is_usb = sp_get_port_usb_vid_pid(serial_port, &vid, &pid) == SP_OK &&
                   vid == 0xFFFF && pid == 0xFFFF;
  if (baudrate == 0 && !device->is_usb) {
    blisp_dlog("UART requires a positive baud rate");
    sp_free_port(serial_port);
    return BLISP_ERR_INVALID_COMMAND;
  }
  // POSIX B0 can hang up a port. USB ISP still needs a nominal rate for sync.
  device->current_baud_rate = baudrate == 0 ? BLISP_DEFAULT_BAUDRATE : baudrate;
  ret = sp_open(serial_port, SP_MODE_READ_WRITE);
  if (ret != SP_OK) {
    blisp_dlog("SP open failed: %d", ret);
    sp_free_port(serial_port);
    return BLISP_ERR_CANT_OPEN_DEVICE;
  }
  if ((ret = sp_set_bits(serial_port, 8)) != SP_OK ||
      (ret = sp_set_parity(serial_port, SP_PARITY_NONE)) != SP_OK ||
      (ret = sp_set_stopbits(serial_port, 1)) != SP_OK ||
      (ret = sp_set_flowcontrol(serial_port, SP_FLOWCONTROL_NONE)) != SP_OK ||
      (ret = sp_set_baudrate(serial_port, device->current_baud_rate)) !=
          SP_OK) {
    blisp_dlog("Failed to configure %s at %u baud, ret: %d",
               sp_get_port_name(serial_port), device->current_baud_rate, ret);
    sp_close(serial_port);
    sp_free_port(serial_port);
    return BLISP_ERR_API_ERROR;
  }
  device->serial_port = serial_port;

  return BLISP_OK;
}

blisp_return_t blisp_send_command(struct blisp_device* device,
                                  uint8_t command,
                                  void* payload,
                                  uint16_t payload_size,
                                  bool add_checksum) {
  int ret;
  struct sp_port* serial_port = device->serial_port;

  if (payload_size > sizeof(device->tx_buffer) - COMMAND_HEADER_BYTES ||
      (payload_size && !payload)) {
    blisp_dlog("Invalid payload for command 0x%02X: %u bytes", command,
               payload_size);
    return BLISP_ERR_INVALID_COMMAND;
  }
  device->tx_buffer[0] = command;
  device->tx_buffer[1] = 0;
  device->tx_buffer[2] = payload_size & 0xFF;
  device->tx_buffer[3] = (payload_size >> 8) & 0xFF;
  if (add_checksum) {
    uint32_t checksum = 0;
    checksum += device->tx_buffer[2] + device->tx_buffer[3];
    for (uint16_t i = 0; i < payload_size; i++) {
      checksum += *(uint8_t*)((uint8_t*)payload + i);
    }
    device->tx_buffer[1] = checksum & 0xFF;
  }
  if (payload_size && payload != device->tx_buffer + COMMAND_HEADER_BYTES) {
    memmove(device->tx_buffer + COMMAND_HEADER_BYTES, payload, payload_size);
  }
  ret =
      sp_blocking_write(serial_port, device->tx_buffer, 4 + payload_size, 1000);
  if (ret != (4 + payload_size)) {
    blisp_dlog("Received error or not written all data: %d", ret);
    return BLISP_ERR_API_ERROR;
  }
  drain(serial_port);

  return BLISP_OK;
}

// Allow twice the 8N1 transfer time plus host latency.
static uint32_t payload_timeout_ms(const struct blisp_device* device,
                                   uint32_t size) {
  uint64_t wire_time_ms =
      (uint64_t)size * UART_BITS_PER_BYTE * 1000 / device->current_baud_rate;
  return PAYLOAD_LATENCY_MS + (uint32_t)(2 * wire_time_ms);
}

static int receive_payload(struct blisp_device* device) {
  struct sp_port* serial_port = device->serial_port;
  uint8_t length_bytes[2];
  int ret = sp_blocking_read(serial_port, length_bytes, sizeof(length_bytes),
                             payload_timeout_ms(device, sizeof(length_bytes)));
  if (ret != (int)sizeof(length_bytes)) {
    blisp_dlog("Failed to receive the payload length, ret: %d", ret);
    return BLISP_ERR_INVALID_RESPONSE;
  }

  uint16_t length = (uint16_t)(length_bytes[0] | (length_bytes[1] << 8));
  if (length > sizeof(device->rx_buffer)) {
    blisp_dlog("Payload of %u bytes exceeds the %zu byte receive buffer",
               length, sizeof(device->rx_buffer));
    return BLISP_ERR_INVALID_RESPONSE;
  }

  ret = sp_blocking_read(serial_port, device->rx_buffer, length,
                         payload_timeout_ms(device, length));
  if (ret != length) {
    blisp_dlog("Failed to receive a %u byte payload, ret: %d", length, ret);
    return BLISP_ERR_INVALID_RESPONSE;
  }
  return length;
}

uint64_t blisp_transfer_deadline_ms(const struct blisp_device* device,
                                    uint32_t size_bytes) {
  uint64_t chunks = size_bytes / MIN_TRANSFER_CHUNK_BYTES + 1;
  return blisp_monotonic_ms() + RESPONSE_TIMEOUT_MS +
         chunks * PAYLOAD_LATENCY_MS + payload_timeout_ms(device, size_bytes);
}

bool blisp_is_past_deadline(uint64_t deadline_ms) {
  return blisp_monotonic_ms() >= deadline_ms;
}

void blisp_discard_input(struct blisp_device* device) {
  struct sp_port* serial_port = device->serial_port;
  uint32_t discarded_size = 0;
  // We use a deadline incase of very slowly arriving bytes

  uint64_t deadline_ms =
      blisp_monotonic_ms() + payload_timeout_ms(device, DISCARD_MAX_BYTES);

  while (discarded_size < DISCARD_MAX_BYTES &&
         !blisp_is_past_deadline(deadline_ms)) {
    // A short USB read does not imply the end of a response.
    int ret = sp_blocking_read_next(serial_port, device->rx_buffer,
                                    sizeof(device->rx_buffer), INPUT_QUIET_MS);
    if (ret <= 0) {
      return;
    }
    discarded_size += (uint32_t)ret;
  }
}

int blisp_receive_response(struct blisp_device* device, bool expect_payload) {
  return blisp_receive_response_timeout(device, expect_payload,
                                        device->serial_timeout);
}

static int decode_status(struct blisp_device* device, bool expect_payload) {
  struct sp_port* serial_port = device->serial_port;
  if (device->rx_buffer[0] == 'O' && device->rx_buffer[1] == 'K') {
    return expect_payload ? receive_payload(device) : BLISP_OK;
  } else if (device->rx_buffer[0] == 'P' && device->rx_buffer[1] == 'D') {
    return BLISP_ERR_PENDING;
  } else if (device->rx_buffer[0] == 'F' && device->rx_buffer[1] == 'L') {
    int ret = sp_blocking_read(serial_port, &device->rx_buffer[2], 2,
                               PAYLOAD_LATENCY_MS);
    if (ret != 2) {
      blisp_dlog("Failed to receive the chip's error code, ret: %d", ret);
      return BLISP_ERR_INVALID_RESPONSE;
    }
    device->error_code = (device->rx_buffer[3] << 8) | (device->rx_buffer[2]);
    blisp_dlog("Chip returned error: %d", device->error_code);
    return BLISP_ERR_CHIP_ERR;
  }
  blisp_dlog("Unexpected status: 0x%02X 0x%02X", device->rx_buffer[0],
             device->rx_buffer[1]);
  return BLISP_ERR_NO_RESPONSE;
}

int blisp_receive_response_timeout(struct blisp_device* device,
                                   bool expect_payload,
                                   uint32_t timeout_ms) {
  int ret =
      sp_blocking_read(device->serial_port, device->rx_buffer, 2, timeout_ms);
  if (ret < 2) {
    blisp_dlog("Failed to receive response, ret: %d", ret);
    return BLISP_ERR_NO_RESPONSE;
  }
  return decode_status(device, expect_payload);
}

// Log the bytes in `rx_buffer` that arrived instead of an acknowledgement.
static void log_handshake_reply(const struct blisp_device* device,
                                int reply_size) {
  char line[sizeof("Could not find 0x4F 0x4B ('O', 'K') in: ") +
            HANDSHAKE_REPLY_BYTES * sizeof("0x00")];
  int length =
      snprintf(line, sizeof(line),
               "Could not find 0x%02X 0x%02X ('O', 'K') in: ", 'O', 'K');
  for (int i = 0; i < reply_size; i++) {
    length += snprintf(line + length, sizeof(line) - (size_t)length, "0x%02X ",
                       device->rx_buffer[i]);
  }
  blisp_dlog("%s", line);
}

blisp_return_t blisp_device_handshake(struct blisp_device* device,
                                      bool in_ef_loader) {
  if (blisp_is_cancelled()) {
    return BLISP_ERR_CANCELLED;
  }
  int ret;
  bool ok = false;
  uint8_t handshake_buffer[600];
  struct sp_port* serial_port = device->serial_port;

  // Changing RTS and DTR resets the chip on some devices; try the toggle incase
  // it works for the user.
  if (!in_ef_loader && !device->is_usb) {
    sp_set_rts(serial_port, SP_RTS_ON);
    sp_set_dtr(serial_port, SP_DTR_ON);
    sleep_ms(50);
    sp_set_dtr(serial_port, SP_DTR_OFF);
    sleep_ms(100);
    sp_set_rts(serial_port, SP_RTS_OFF);
    sleep_ms(50);  // Wait a bit so BootROM can init
  }

  uint32_t bytes_count = (uint32_t)(device->chip->handshake_byte_multiplier *
                                    (float)device->current_baud_rate / 10.0f);
  if (bytes_count > 600)
    bytes_count = 600;
  memset(handshake_buffer, 'U', bytes_count);

  for (uint8_t i = 0; i < 5; i++) {
    if (blisp_is_cancelled()) {
      return BLISP_ERR_CANCELLED;
    }
    // Try sync first: the USB reset string can disrupt a running BL70x loader.
    if (!in_ef_loader && device->is_usb && i > 0) {
      sp_blocking_write(serial_port, "BOUFFALOLAB5555RESET\0\0", 22, 100);
      drain(serial_port);
    }
    ret = sp_blocking_write(serial_port, handshake_buffer, bytes_count, 500);
    // not sure about Apple part, but FreeBSD needs it
    drain(serial_port);
    if (ret < 0) {
      blisp_dlog("Handshake write failed, ret %d", ret);
      return BLISP_ERR_API_ERROR;
    }

    if (!in_ef_loader && !device->is_usb) {
      sp_drain(serial_port);                // Wait for write to send all data
      sp_flush(serial_port, SP_BUF_INPUT);  // Flush garbage out of RX
    }

    if (blisp_chip_is_bl808_family(device->chip)) {
      sleep_ms(300);
      static const uint8_t second_handshake[] = {0x50, 0x00, 0x08, 0x00,
                                                 0x38, 0xF0, 0x00, 0x20,
                                                 0x00, 0x00, 0x00, 0x18};
      ret = sp_blocking_write(serial_port, second_handshake,
                              sizeof(second_handshake), 300);
      if (ret < 0) {
        blisp_dlog("Second handshake write failed, ret %d", ret);
        return BLISP_ERR_API_ERROR;
      }
    }

    ret = sp_blocking_read(serial_port, device->rx_buffer,
                           HANDSHAKE_REPLY_BYTES, 50);
    if (ret >= 2) {
      for (uint8_t j = 0; j < (ret - 1); j++) {
        if (device->rx_buffer[j] == 'O' && device->rx_buffer[j + 1] == 'K') {
          ok = true;
        }
      }
    }

    if (ok) {
      return BLISP_OK;
    } else {
      blisp_dlog(
          "Received incorrect handshake response from chip (attempt %d/5).",
          i + 1);
      log_handshake_reply(device, ret);
    }
  }

  blisp_dlog("Did not receive correct response from chip after 5 attempts.");
  return BLISP_ERR_NO_RESPONSE;
}

bool blisp_is_boot2_info(const struct blisp_chip* chip,
                         const struct blisp_boot_info* boot_info) {
  return blisp_chip_is_bl808_family(chip) &&
         memcmp(boot_info->chip_id, boot2_chip_id, sizeof(boot2_chip_id)) == 0;
}

static blisp_return_t probe_bl808(struct blisp_device* device) {
  struct blisp_boot_info info;
  uint32_t previous_timeout = device->serial_timeout;
  device->serial_timeout = BL808_PROBE_TIMEOUT_MS;
  blisp_return_t ret = blisp_device_get_boot_info(device, &info);
  device->serial_timeout = previous_timeout;
  // A late flash read reply can look like boot info.
  if (ret == BLISP_OK && device->is_boot2 &&
      !blisp_is_boot2_info(device->chip, &info)) {
    return BLISP_ERR_INVALID_RESPONSE;
  }
  return ret;
}

static blisp_return_t sleep_unless_cancelled(uint32_t duration_ms) {
  while (duration_ms > 0) {
    if (blisp_is_cancelled()) {
      return BLISP_ERR_CANCELLED;
    }
    uint32_t slice_ms =
        duration_ms < CANCEL_POLL_MS ? duration_ms : CANCEL_POLL_MS;
    sleep_ms((int)slice_ms);
    duration_ms -= slice_ms;
  }
  return blisp_check_cancelled();
}

// Let the ROM discard any incomplete command, then sync again.
static blisp_return_t resync_bl808(struct blisp_device* device) {
  blisp_return_t ret = sleep_unless_cancelled(BL808_COMMAND_IDLE_MS +
                                              BL808_COMMAND_IDLE_MARGIN_MS);
  if (ret != BLISP_OK) {
    return ret;
  }
  blisp_discard_input(device);
  ret = blisp_device_handshake(device, true);
  if (ret == BLISP_ERR_CANCELLED) {
    return ret;
  }
  blisp_discard_input(device);
  return ret == BLISP_OK ? probe_bl808(device) : ret;
}

blisp_return_t blisp_recover(struct blisp_device* device) {
  if (blisp_is_cancelled()) {
    return BLISP_ERR_CANCELLED;
  }
  blisp_discard_input(device);
  if (!blisp_chip_is_bl808_family(device->chip)) {
    return BLISP_OK;
  }

  // Over USB, the rest of a cut-off reply can arrive only after the next
  // command, so discard it and ask again.
  const int max_probes =
      device->is_boot2 ? BOOT2_RECOVER_MAX_PROBES : BL808_RECOVER_MAX_PROBES;
  blisp_return_t ret = probe_bl808(device);
  for (int probe = 1; ret != BLISP_OK && probe < max_probes; ++probe) {
    if (blisp_is_cancelled()) {
      return BLISP_ERR_CANCELLED;
    }
    blisp_discard_input(device);
    ret = probe_bl808(device);
  }
  // A running boot2 would take the sync bytes for a command, and wait for a
  // payload that never comes.
  for (int attempt = 0; ret != BLISP_OK && !device->is_boot2 &&
                        attempt < BL808_RECOVER_MAX_ATTEMPTS;
       ++attempt) {
    ret = resync_bl808(device);
    if (ret == BLISP_ERR_CANCELLED) {
      return ret;
    }
  }
  if (ret != BLISP_OK) {
    blisp_dlog("BL808 recovery failed: boot info unavailable (%d)", ret);
    return ret;
  }
  if (device->is_boot2) {
    // The other probes' replies can arrive together after a stall. boot2 has
    // no XIP mode to leave: it only acknowledges those commands.
    blisp_discard_input(device);
    return BLISP_OK;
  }
  // A missing XIP acknowledgement leaves the controller state unknown.
  ret = blisp_send_command(device, BLISP_CMD_XIP_READ_FINISH, NULL, 0, true);
  if (ret == BLISP_OK) {
    ret = blisp_receive_response(device, false);
  }
  if (ret != BLISP_OK) {
    blisp_dlog("BL808 recovery failed: cannot exit XIP mode (%d)", ret);
  }
  return ret;
}

blisp_return_t blisp_device_get_boot_info(struct blisp_device* device,
                                          struct blisp_boot_info* boot_info) {
  int ret;

  ret = blisp_send_command(device, BLISP_CMD_GET_BOOTINFO, NULL, 0, false);
  if (ret < 0)
    return ret;

  ret = blisp_receive_response(device, true);
  if (ret < 0)
    return ret;

  bool is_bl70x = device->chip->type == BLISP_CHIP_BL70X;
  size_t chip_id_offset =
      is_bl70x ? BOOT_INFO_BL70X_CHIP_ID_OFFSET : BOOT_INFO_CHIP_ID_OFFSET;
  size_t chip_id_size =
      is_bl70x ? BOOT_INFO_BL70X_CHIP_ID_SIZE : BOOT_INFO_CHIP_ID_SIZE;
  size_t full_size = chip_id_offset + chip_id_size;
  // Only BL808 setup requires the pin configuration from boot info.
  size_t required_size = blisp_chip_is_bl808_family(device->chip)
                             ? full_size
                             : sizeof(boot_info->boot_rom_version);
  if ((size_t)ret < required_size) {
    blisp_dlog("Boot info of %d bytes is too short", ret);
    return BLISP_ERR_INVALID_RESPONSE;
  }

  memset(boot_info, 0, sizeof(*boot_info));
  memcpy(boot_info->boot_rom_version, &device->rx_buffer[0],
         sizeof(boot_info->boot_rom_version));
  if ((size_t)ret < full_size) {
    return BLISP_OK;
  }
  memcpy(boot_info->chip_id, &device->rx_buffer[chip_id_offset], chip_id_size);

  const uint8_t* sw_usage_0 = &device->rx_buffer[BOOT_INFO_SW_USAGE_0_OFFSET];
  boot_info->sw_usage_0 =
      (uint32_t)sw_usage_0[0] | (uint32_t)sw_usage_0[1] << 8 |
      (uint32_t)sw_usage_0[2] << 16 | (uint32_t)sw_usage_0[3] << 24;

  return BLISP_OK;
}

blisp_return_t blisp_device_load_boot_header(struct blisp_device* device,
                                             uint8_t* boot_header) {
  blisp_return_t ret;
  ret = blisp_send_command(device, 0x11, boot_header, 176, false);
  if (ret < 0)
    return ret;
  ret = blisp_receive_response(device, false);
  if (ret < 0)
    return ret;

  return BLISP_OK;
}

blisp_return_t blisp_device_load_segment_header(
    struct blisp_device* device,
    struct blisp_segment_header* segment_header) {
  int ret;
  ret = blisp_send_command(device, 0x17, segment_header, 16, false);
  if (ret < 0)
    return ret;
  // The reply only repeats the header.
  ret = blisp_receive_response(device, true);
  if (ret < 0)
    return ret;

  return BLISP_OK;
}

blisp_return_t blisp_device_load_segment_data(struct blisp_device* device,
                                              uint8_t* segment_data,
                                              uint32_t segment_data_length) {
  blisp_return_t ret;
  if (segment_data_length > sizeof(device->tx_buffer) - COMMAND_HEADER_BYTES) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  ret = blisp_send_command(device, 0x18, segment_data, segment_data_length,
                           false);
  if (ret < 0)
    return ret;
  ret = blisp_receive_response(device, false);
  if (ret < 0)
    return ret;

  return BLISP_OK;
}

blisp_return_t blisp_device_check_image(struct blisp_device* device) {
  blisp_return_t ret;
  ret = blisp_send_command(device, 0x19, NULL, 0, false);
  if (ret < 0)
    return ret;
  ret = blisp_receive_response(device, false);
  if (ret < 0)
    return ret;

  return BLISP_OK;
}

blisp_return_t blisp_device_write_memory(struct blisp_device* device,
                                         uint32_t address,
                                         uint32_t value,
                                         bool wait_for_res) {
  blisp_return_t ret;
  uint8_t payload[8];
  blisp_store_u32_le(payload, address);
  blisp_store_u32_le(payload + 4, value);
  ret = blisp_send_command(device, 0x50, payload, 8, true);
  if (ret < 0)
    return ret;
  if (wait_for_res) {
    ret = blisp_receive_response(device, false);
    if (ret < 0)
      return ret;
  }

  return BLISP_OK;
}

blisp_return_t blisp_device_run_image(struct blisp_device* device) {
  blisp_return_t ret;

  if (device->chip->type == BLISP_CHIP_BL70X) {  // ERRATA
    ret = blisp_device_write_memory(device, 0x4000F100, 0x4E424845, true);
    if (ret < 0)
      return ret;
    ret = blisp_device_write_memory(device, 0x4000F104, 0x22010000, true);
    if (ret < 0)
      return ret;
    ret = blisp_device_write_memory(device, 0x40000018, 0x00000002, false);
    if (ret < 0)
      return ret;
    return BLISP_OK;
  }

  ret = blisp_send_command(device, 0x1A, NULL, 0, false);
  if (ret < 0)
    return ret;
  ret = blisp_receive_response(device, false);
  if (ret < 0)
    return ret;

  return BLISP_OK;
}

// Each pending reply ('PD') restarts the reply timeout but not `deadline_ms`,
// the limit for the whole erase.
static blisp_return_t wait_for_erase(struct blisp_device* device,
                                     uint32_t bl808_timeout_ms,
                                     uint64_t deadline_ms) {
  // The BL808 ROM can stay silent until the erase ends, so it gets a longer
  // reply timeout.
  uint32_t timeout_ms = blisp_chip_is_bl808_family(device->chip)
                            ? bl808_timeout_ms
                            : device->serial_timeout;
  while (true) {
    blisp_return_t ret =
        blisp_receive_response_timeout(device, false, timeout_ms);
    if (ret != BLISP_ERR_PENDING) {
      return ret;
    }
    if (blisp_is_past_deadline(deadline_ms)) {
      blisp_dlog("The chip still reports a pending erase after the deadline");
      return BLISP_ERR_TIMEOUT;
    }
  }
}

static uint64_t count_erase_sectors(const struct blisp_device* device,
                                    uint32_t start,
                                    uint32_t end) {
  return (uint64_t)(end / device->sector_size_bytes) -
         start / device->sector_size_bytes + 1;
}

// SDK bflb_sflash.c polls at 500 us intervals, up to 3 * time_e_sector.
static uint32_t sector_erase_budget_ms(const struct blisp_device* device) {
  uint32_t budget_ms = 2u * device->sector_erase_ms;
  return budget_ms < MIN_SECTOR_TIMEOUT_MS ? MIN_SECTOR_TIMEOUT_MS : budget_ms;
}

static uint64_t erase_duration_limit_ms(const struct blisp_device* device,
                                        uint32_t start,
                                        uint32_t end) {
  uint64_t limit_ms =
      RESPONSE_TIMEOUT_MS +
      count_erase_sectors(device, start, end) * sector_erase_budget_ms(device);
  return limit_ms < MIN_ERASE_DEADLINE_MS ? MIN_ERASE_DEADLINE_MS : limit_ms;
}

static uint32_t bl808_erase_timeout_ms(const struct blisp_device* device,
                                       uint32_t start,
                                       uint32_t end) {
  uint64_t sectors = count_erase_sectors(device, start, end);
  uint32_t per_sector_ms = sector_erase_budget_ms(device);
  uint64_t timeout_ms = RESPONSE_TIMEOUT_MS + sectors * per_sector_ms;
  // Allow at least one 64 KiB block at the configured sector erase rate.
  uint32_t max_ms =
      RESPONSE_TIMEOUT_MS +
      (BLISP_FLASH_BLOCK_BYTES / BLISP_SECTOR_SIZE_BYTES) * per_sector_ms;
  if (max_ms < BL808_ERASE_MAX_TIMEOUT_MS) {
    max_ms = BL808_ERASE_MAX_TIMEOUT_MS;
  }
  return timeout_ms < max_ms ? (uint32_t)timeout_ms : max_ms;
}

blisp_return_t blisp_device_flash_erase(struct blisp_device* device,
                                        uint32_t start_address,
                                        uint32_t end_address) {
  if (start_address > end_address || !device->sector_size_bytes ||
      blisp_check_flash_range(device, start_address,
                              (uint64_t)end_address - start_address + 1)) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  uint8_t payload[8];
  blisp_store_u32_le(payload, start_address);
  blisp_store_u32_le(payload + 4, end_address);
  blisp_report_progress(BLISP_STAGE_ERASE, 0, 0);
  uint64_t deadline_ms =
      blisp_monotonic_ms() +
      erase_duration_limit_ms(device, start_address, end_address);
  blisp_return_t ret = blisp_send_command(device, BLISP_CMD_FLASH_ERASE,
                                          payload, sizeof(payload), true);
  if (ret != BLISP_OK) {
    return ret;
  }
  return wait_for_erase(
      device, bl808_erase_timeout_ms(device, start_address, end_address),
      deadline_ms);
}

blisp_return_t blisp_device_chip_erase(struct blisp_device* device) {
  // boot2 ignores the command, so waiting for a reply would take minutes.
  if (device->is_boot2) {
    blisp_dlog("The boot2 loader cannot erase the entire chip");
    return BLISP_ERR_NOT_IMPLEMENTED;
  }
  blisp_report_progress(BLISP_STAGE_ERASE, 0, 0);
  uint32_t timeout_ms = RESPONSE_TIMEOUT_MS + 2u * device->chip_erase_ms;
  if (timeout_ms < MIN_CHIP_TIMEOUT_MS) {
    timeout_ms = MIN_CHIP_TIMEOUT_MS;
  }
  uint64_t deadline_ms = blisp_monotonic_ms() + timeout_ms;
  blisp_return_t ret =
      blisp_send_command(device, BLISP_CMD_FLASH_CHIPERASE, NULL, 0, true);
  if (ret != BLISP_OK) {
    return ret;
  }
  return wait_for_erase(device, timeout_ms, deadline_ms);
}

blisp_return_t blisp_device_flash_write(struct blisp_device* device,
                                        uint32_t start_address,
                                        uint8_t* payload,
                                        uint32_t payload_size) {
  const size_t max_bytes =
      sizeof(device->tx_buffer) - COMMAND_HEADER_BYTES - FLASH_ADDRESS_BYTES;
  if (!payload || payload_size > max_bytes ||
      blisp_check_flash_range(device, start_address, payload_size)) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  uint8_t* buffer = device->tx_buffer + COMMAND_HEADER_BYTES;
  memmove(buffer + FLASH_ADDRESS_BYTES, payload, payload_size);
  blisp_store_u32_le(buffer, start_address);
  blisp_return_t ret =
      blisp_send_command(device, BLISP_CMD_FLASH_WRITE, buffer,
                         (uint16_t)(payload_size + FLASH_ADDRESS_BYTES), true);
  return ret == BLISP_OK ? blisp_receive_response(device, false) : ret;
}

blisp_return_t blisp_device_program_check(struct blisp_device* device) {
  int ret = blisp_send_command(device, 0x3A, NULL, 0, true);
  if (ret < 0)
    return ret;
  ret = blisp_receive_response(device, false);
  if (ret < 0)
    return ret;

  return BLISP_OK;
}

static blisp_return_t read_memory_u32(struct blisp_device* device,
                                      uint32_t address,
                                      uint32_t* value) {
  uint8_t payload[8];
  blisp_store_u32_le(payload, address);
  blisp_store_u32_le(payload + 4, sizeof(*value));
  blisp_return_t ret = blisp_send_command(device, BLISP_CMD_MEM_READ, payload,
                                          sizeof(payload), true);
  if (ret != BLISP_OK) {
    return ret;
  }
  int received = blisp_receive_response(device, true);
  if (received < 0) {
    return (blisp_return_t)received;
  }
  if (received != (int)sizeof(*value)) {
    blisp_dlog("Expected %zu bytes of memory at 0x%08" PRIX32 ", got %d",
               sizeof(*value), address, received);
    return BLISP_ERR_INVALID_RESPONSE;
  }
  *value = blisp_load_u32_le(device->rx_buffer);
  return BLISP_OK;
}

// Firmware can enter the ROM by forcing a UART boot, and a reset alone would
// return there. Let the boot pin decide again.
static blisp_return_t clear_bl808_uart_boot(struct blisp_device* device) {
  uint32_t current;
  blisp_return_t ret =
      read_memory_u32(device, BL808_HBN_RSV2_ADDRESS, &current);
  if (ret != BLISP_OK) {
    blisp_dlog("Failed to read the BL808 boot source, ret: %d", ret);
    return ret;
  }
  if ((current & BL808_RELEASE_CORE_MASK) != BL808_RELEASE_CORE_FLAG ||
      (current & BL808_HAND_OFF_MASK) != BL808_HAND_OFF_UART) {
    return BLISP_OK;
  }

  // The other bits hold unrelated retained state.
  uint32_t cleared = current & ~BL808_HAND_OFF_MASK;
  uint32_t actual = current;
  ret = blisp_device_write_memory(device, BL808_HBN_RSV2_ADDRESS, cleared,
                                  true);
  if (ret == BLISP_OK) {
    ret = read_memory_u32(device, BL808_HBN_RSV2_ADDRESS, &actual);
  }
  if (ret == BLISP_OK && actual != cleared) {
    ret = BLISP_ERR_VERIFY_FAILED;
  }
  if (ret != BLISP_OK) {
    blisp_dlog("Failed to clear the BL808 UART boot request, ret: %d", ret);
  }
  return ret;
}

blisp_return_t blisp_device_reset(struct blisp_device* device) {
  // boot2 only runs when the ROM boots from flash, and cannot access memory.
  if (blisp_chip_is_bl808_family(device->chip) && !device->is_boot2) {
    blisp_return_t boot_ret = clear_bl808_uart_boot(device);
    if (boot_ret != BLISP_OK) {
      return boot_ret;
    }
  }
  // Intentionally continue to the common reset command: clearing the BL808
  // UART boot request only selects the boot source for the next reset.
  blisp_return_t ret = blisp_send_command(device, 0x21, NULL, 0, true);
  if (ret < 0)
    return ret;
  // Reset can disconnect USB before the ROM sends its acknowledgement.
  int received = sp_blocking_read(device->serial_port, device->rx_buffer, 2,
                                  device->serial_timeout);
  return received == 2 ? decode_status(device, false) : BLISP_OK;
}

void blisp_device_close(struct blisp_device* device) {
  struct sp_port* serial_port = device->serial_port;
  if (sp_close(serial_port) != SP_OK) {
    blisp_dlog("Failed to close serial port");
  }
  sp_free_port(serial_port);
  device->serial_port = NULL;
}

blisp_return_t bl808_load_clock_para(struct blisp_device* device,
                                     bool irq_en,
                                     uint32_t baudrate) {
#define bl808_load_clock_para_payload_size 36
  static_assert(bl808_load_clock_para_payload_size ==
                    sizeof(struct bl808_boot_clk_cfg_t) + 8,
                "BL808 clock parameter struct size mismatch");
  uint8_t payload[bl808_load_clock_para_payload_size] = {0};

  uint32_t irq_enable = irq_en ? 1 : 0;
  memcpy(&payload[0], &irq_enable, 4);
  memcpy(&payload[4], &baudrate, 4);
  memcpy(&payload[8], &bl808_header.clk_cfg,
         sizeof(struct bl808_boot_clk_cfg_t));

  blisp_return_t ret =
      blisp_send_command(device, BLISP_CMD_CLK_SET, payload,
                         bl808_load_clock_para_payload_size, true);
  if (ret < 0)
    return ret;
  ret = blisp_receive_response(device, false);
  if (ret < 0)
    return ret;
  sleep_ms(BL808_CLOCK_SETTLE_MS);

  return BLISP_OK;
}
