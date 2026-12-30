// SPDX-License-Identifier: MIT
#include "blisp_session.h"
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "blisp_bl808_flash.h"
#include "blisp_context.h"
#include "blisp_easy.h"
#include "blisp_protocol.h"
#include "blisp_struct.h"

#define BYTES_PER_KIB 1024
// Keep the wait short when no loader is running to answer.
#define LOADER_PROBE_TIMEOUT_MS 500
#define BL70X_CHIP_ID_BYTES 8
#define DEFAULT_CHIP_ID_BYTES 6
// A running flash loader reports 255.255.255.255 as its ROM version.
#define LOADER_VERSION_BYTE 0xFF

struct blisp_session {
  struct blisp_device device;
  struct blisp_callbacks callbacks;
  bool is_prepared;
  struct blisp_session_info info;
};

static struct blisp_chip* find_chip(enum blisp_chip_type type) {
  switch (type) {
    case BLISP_CHIP_BL60X:
      return &blisp_chip_bl60x;
    case BLISP_CHIP_BL70X:
      return &blisp_chip_bl70x;
    case BLISP_CHIP_BL808:
      return &blisp_chip_bl808;
    case BLISP_CHIP_BL606P:
      return &blisp_chip_bl606p;
    default:
      return NULL;
  }
}

static bool is_filled_with(const uint8_t* bytes, size_t size, uint8_t value) {
  for (size_t i = 0; i < size; i++) {
    if (bytes[i] != value) {
      return false;
    }
  }
  return true;
}

static blisp_return_t open_device(struct blisp_session* session,
                                  const struct blisp_session_options* options) {
  struct blisp_chip* chip = find_chip(options->chip);
  if (chip == NULL) {
    blisp_log(BLISP_LOG_ERROR, "Chip type is invalid.");
    return BLISP_ERR_INVALID_CHIP_TYPE;
  }
  blisp_return_t ret = blisp_device_init(&session->device, chip);
  if (ret != BLISP_OK) {
    blisp_log(BLISP_LOG_ERROR, "Failed to init device, ret: %d", ret);
    return ret;
  }
  ret = blisp_device_open(&session->device, options->port_name,
                          options->baud_rate);
  if (ret == BLISP_ERR_DEVICE_NOT_FOUND) {
    blisp_log(BLISP_LOG_ERROR, "Device not found");
  } else if (ret != BLISP_OK) {
    blisp_log(BLISP_LOG_ERROR, "Failed to open device, ret: %d", ret);
  }
  return ret;
}

blisp_return_t blisp_session_open(const struct blisp_session_options* options,
                                  struct blisp_session** session) {
  if (session == NULL) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  *session = NULL;
  if (options == NULL) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  struct blisp_session* opened = calloc(1, sizeof(*opened));
  if (opened == NULL) {
    return BLISP_ERR_OUT_OF_MEMORY;
  }
  opened->callbacks = options->callbacks;

  const struct blisp_callbacks* previous =
      blisp_context_swap(&opened->callbacks);
  blisp_return_t ret = open_device(opened, options);
  blisp_context_swap(previous);

  if (ret != BLISP_OK) {
    free(opened);
    return ret;
  }
  *session = opened;
  return BLISP_OK;
}

// Parse the config, if any, into `config` and set `*has_config`.
static blisp_return_t read_flash_options(
    const struct blisp_chip* chip,
    const struct blisp_flash_options* options,
    struct bl808_spi_flash_cfg_t* config,
    bool* has_config) {
  *has_config = options->config_data != NULL;
  const char* name =
      options->config_name != NULL ? options->config_name : "(unnamed)";
  // Falling back to detected settings would ignore the caller's choice.
  if (!*has_config &&
      (options->config_name != NULL || options->config_size_bytes != 0)) {
    blisp_log(BLISP_LOG_ERROR, "Flash config file %s has no data.", name);
    return BLISP_ERR_INVALID_COMMAND;
  }
  if (options->allow_default &&
      (*has_config || !blisp_chip_is_bl808_family(chip))) {
    blisp_log(BLISP_LOG_ERROR,
              "Allowing the default flash config requires bl808 or bl606p and "
              "cannot be combined with a flash config file.");
    return BLISP_ERR_FLASH_CONFIG;
  }
  if (!*has_config) {
    return BLISP_OK;
  }
  if (!blisp_chip_is_bl808_family(chip)) {
    blisp_log(BLISP_LOG_ERROR,
              "Flash config file %s can't be used: flash config files are only "
              "supported for the bl808 and bl606p, not for the %s.",
              name, chip->type_str);
    return BLISP_ERR_INVALID_CHIP_TYPE;
  }
  blisp_return_t ret =
      blisp_flash_config_parse(options->config_name, options->config_data,
                               options->config_size_bytes, config);
  if (ret == BLISP_OK) {
    blisp_log(BLISP_LOG_INFO, "Using flash config file %s", name);
  }
  return ret;
}

static blisp_return_t connect_to_chip(struct blisp_device* device,
                                      struct blisp_boot_info* boot_info) {
  // An active loader expects a command, not another sync sequence.
  uint32_t previous_timeout = device->serial_timeout;
  device->serial_timeout = LOADER_PROBE_TIMEOUT_MS;
  blisp_log(BLISP_LOG_INFO, "Testing if we can skip the handshake...");
  blisp_return_t ret = blisp_device_get_boot_info(device, boot_info);
  device->serial_timeout = previous_timeout;
  if (ret == BLISP_OK) {
    blisp_log(BLISP_LOG_INFO, "Skipping handshake!");
    return BLISP_OK;
  }

  // An error reply to the probe says nothing about the operation.
  device->error_code = 0;
  blisp_log(BLISP_LOG_INFO, "We can't; ignore the previous error.");
  if (blisp_is_cancelled()) {
    return BLISP_ERR_CANCELLED;
  }
  blisp_log(BLISP_LOG_INFO, "Sending a handshake...");
  ret = blisp_device_handshake(device, false);
  if (ret == BLISP_ERR_CANCELLED) {
    return ret;
  }
  if (ret != BLISP_OK) {
    blisp_log(BLISP_LOG_ERROR, "Failed to handshake with device, ret: %d", ret);
    return ret;
  }

  blisp_log(BLISP_LOG_INFO, "Handshake successful!");
  if (blisp_is_cancelled()) {
    return BLISP_ERR_CANCELLED;
  }
  blisp_log(BLISP_LOG_INFO, "Getting chip info...");
  ret = blisp_device_get_boot_info(device, boot_info);
  if (ret != BLISP_OK) {
    blisp_log(BLISP_LOG_ERROR, "Failed to get boot info, ret: %d", ret);
  }
  return ret;
}

static void store_boot_info(struct blisp_session* session,
                            const struct blisp_boot_info* boot_info) {
  struct blisp_session_info* info = &session->info;
  const uint8_t* version = boot_info->boot_rom_version;
  memcpy(info->boot_rom_version, version, sizeof(info->boot_rom_version));
  info->boot_rom_version_known = !is_filled_with(
      version, sizeof(info->boot_rom_version), LOADER_VERSION_BYTE);

  if (session->device.is_boot2) {
    // boot2 also sends a fixed ROM version.
    info->boot_rom_version_known = false;
    blisp_log(BLISP_LOG_WARN,
              "Connected to boot2 in the flash, not to the boot ROM. It cannot "
              "erase the entire chip or report the chip ID, and normally "
              "refuses to change the flash below 0xE000.");
    return;
  }

  uint8_t id_size = session->device.chip->type == BLISP_CHIP_BL70X
                        ? BL70X_CHIP_ID_BYTES
                        : DEFAULT_CHIP_ID_BYTES;
  char id_text[2 * BL70X_CHIP_ID_BYTES + 1];
  for (uint8_t i = 0; i < id_size; i++) {
    snprintf(&id_text[2 * i], sizeof("00"), "%02X", boot_info->chip_id[i]);
  }
  blisp_log(BLISP_LOG_INFO, "BootROM version %d.%d.%d.%d, ChipID: %s",
            version[0], version[1], version[2], version[3], id_text);

  // blisp_device_get_boot_info leaves zeros if the reply has no ID.
  if (!is_filled_with(boot_info->chip_id, id_size, 0x00) &&
      !is_filled_with(boot_info->chip_id, id_size, 0xFF)) {
    memcpy(info->chip_id, boot_info->chip_id, id_size);
    info->chip_id_size_bytes = id_size;
  }
}

static void store_jedec_id(struct blisp_session_info* info,
                           const uint8_t jedec_id[BLISP_JEDEC_ID_SIZE]) {
  memcpy(info->jedec_id, jedec_id, BLISP_JEDEC_ID_SIZE);
  info->jedec_id_known = true;
}

static blisp_return_t prepare_bl808_flash(
    struct blisp_session* session,
    uint32_t sw_usage_0,
    const struct bl808_spi_flash_cfg_t* user_config,
    bool allow_default) {
  struct blisp_device* device = &session->device;
  if (blisp_is_cancelled()) {
    return BLISP_ERR_CANCELLED;
  }
  blisp_log(BLISP_LOG_INFO, "Setting clock parameters ...");
  blisp_return_t ret =
      bl808_load_clock_para(device, true, device->current_baud_rate);
  if (ret != BLISP_OK) {
    blisp_log(BLISP_LOG_ERROR, "Failed to set clock parameters, ret: %d", ret);
    return ret;
  }

  blisp_log(BLISP_LOG_INFO, "Detecting flash ...");
  struct bl808_flash_info flash_info;
  ret = bl808_flash_detect(device, sw_usage_0, &flash_info);
  if (ret == BLISP_ERR_CANCELLED) {
    return ret;
  }
  if (ret != BLISP_OK) {
    blisp_log(BLISP_LOG_ERROR, "Failed to detect the flash, ret: %d", ret);
    return ret;
  }
  store_jedec_id(&session->info, flash_info.jedec_id);

  char capacity[sizeof("4294967295 KiB")] = "unknown";
  if (flash_info.capacity != 0) {
    snprintf(capacity, sizeof(capacity), "%" PRIu32 " KiB",
             flash_info.capacity / BYTES_PER_KIB);
  }
  blisp_log(BLISP_LOG_INFO,
            "Flash pin setting: 0x%02X, JEDEC ID: %02x%02x%02x, capacity: %s",
            flash_info.pin_cfg, flash_info.jedec_id[0], flash_info.jedec_id[1],
            flash_info.jedec_id[2], capacity);

  if (blisp_is_cancelled()) {
    return BLISP_ERR_CANCELLED;
  }
  blisp_log(BLISP_LOG_INFO, "Setting flash parameters ...");
  ret = bl808_flash_configure(device, &flash_info, user_config, allow_default);
  if (ret != BLISP_OK) {
    blisp_log(BLISP_LOG_ERROR, "Failed to set flash parameters, ret: %d", ret);
  }
  return ret;
}

static blisp_return_t upload_loader(struct blisp_device* device) {
  uint8_t* loader = NULL;
  int64_t loader_size = device->chip->load_eflash_loader(0, &loader);
  if (loader == NULL || loader_size <= 0 || loader_size > UINT32_MAX) {
    free(loader);
    blisp_log(BLISP_LOG_ERROR, "Failed to load eflash_loader, ret: %d",
              BLISP_ERR_OUT_OF_MEMORY);
    return BLISP_ERR_OUT_OF_MEMORY;
  }
  struct blisp_easy_transport transport =
      blisp_easy_transport_new_from_memory(loader, (uint32_t)loader_size);
  blisp_return_t ret =
      (blisp_return_t)blisp_easy_load_ram_app(device, &transport, NULL);
  free(loader);
  if (ret != BLISP_OK && ret != BLISP_ERR_CANCELLED) {
    blisp_log(BLISP_LOG_ERROR, "Failed to load eflash_loader, ret: %d", ret);
  }
  return ret;
}

static blisp_return_t start_loader(struct blisp_device* device) {
  if (blisp_is_cancelled()) {
    return BLISP_ERR_CANCELLED;
  }
  blisp_return_t ret = upload_loader(device);
  if (ret != BLISP_OK) {
    return ret;
  }
  if (blisp_is_cancelled()) {
    return BLISP_ERR_CANCELLED;
  }
  ret = blisp_device_check_image(device);
  if (ret != BLISP_OK) {
    blisp_log(BLISP_LOG_ERROR, "Failed to check image, ret: %d", ret);
    return ret;
  }
  if (blisp_is_cancelled()) {
    return BLISP_ERR_CANCELLED;
  }
  ret = blisp_device_run_image(device);
  if (ret != BLISP_OK) {
    blisp_log(BLISP_LOG_ERROR, "Failed to run image, ret: %d", ret);
    return ret;
  }

  blisp_log(BLISP_LOG_INFO, "Sending a handshake...");
  ret = blisp_device_handshake(device, true);
  if (ret == BLISP_ERR_CANCELLED) {
    return ret;
  }
  if (ret != BLISP_OK) {
    blisp_log(BLISP_LOG_ERROR, "Failed to handshake with device, ret: %d", ret);
    return ret;
  }
  blisp_log(BLISP_LOG_INFO, "Handshake with eflash_loader successful.");
  return BLISP_OK;
}

static blisp_return_t prepare_loader_flash(struct blisp_session* session) {
  struct blisp_device* device = &session->device;
  blisp_return_t ret = BLISP_OK;
  if (session->info.boot_rom_version_known) {
    ret = start_loader(device);
  } else {
    blisp_log(BLISP_LOG_INFO, "Device already in eflash_loader.");
  }
  if (ret == BLISP_OK) {
    ret = blisp_check_cancelled();
  }
  if (ret != BLISP_OK) {
    return ret;
  }

  uint8_t jedec_id[BLISP_JEDEC_ID_SIZE];
  ret = blisp_device_read_jedec_id(device, jedec_id);
  if (ret != BLISP_OK) {
    blisp_log(BLISP_LOG_ERROR, "Cannot identify %s flash, ret: %d",
              device->chip->type_str, ret);
    return ret;
  }
  store_jedec_id(&session->info, jedec_id);
  return BLISP_OK;
}

static blisp_return_t prepare_session(
    struct blisp_session* session,
    const struct blisp_flash_options* options) {
  struct blisp_device* device = &session->device;
  struct bl808_spi_flash_cfg_t config;
  bool has_config;
  blisp_return_t ret =
      read_flash_options(device->chip, options, &config, &has_config);
  if (ret != BLISP_OK) {
    return ret;
  }

  struct blisp_boot_info boot_info;
  ret = connect_to_chip(device, &boot_info);
  if (ret != BLISP_OK) {
    return ret;
  }
  device->is_boot2 = blisp_is_boot2_info(device->chip, &boot_info);
  store_boot_info(session, &boot_info);

  ret = blisp_chip_is_bl808_family(device->chip)
            ? prepare_bl808_flash(session, boot_info.sw_usage_0,
                                  has_config ? &config : NULL,
                                  options->allow_default)
            : prepare_loader_flash(session);
  if (ret != BLISP_OK) {
    return ret;
  }
  session->info.capacity_bytes = device->flash_limit_bytes <= UINT32_MAX
                                     ? (uint32_t)device->flash_limit_bytes
                                     : 0;
  session->info.sector_size_bytes = device->sector_size_bytes;
  return BLISP_OK;
}

blisp_return_t blisp_session_prepare(
    struct blisp_session* session,
    const struct blisp_flash_options* flash_options) {
  static const struct blisp_flash_options default_options = {0};
  if (session == NULL) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  session->device.error_code = 0;
  session->is_prepared = false;
  memset(&session->info, 0, sizeof(session->info));

  const struct blisp_callbacks* previous =
      blisp_context_swap(&session->callbacks);
  blisp_return_t ret = blisp_check_cancelled();
  if (ret == BLISP_OK) {
    ret = prepare_session(
        session, flash_options != NULL ? flash_options : &default_options);
  }
  blisp_context_swap(previous);

  session->is_prepared = ret == BLISP_OK;
  return ret;
}

blisp_return_t blisp_session_get_info(const struct blisp_session* session,
                                      struct blisp_session_info* info) {
  if (session == NULL || info == NULL || !session->is_prepared) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  *info = session->info;
  return BLISP_OK;
}

/**
 * Start an operation on a prepared session. Only BLISP_OK activates the
 * session's callbacks, and the caller then restores `*previous`.
 */
static blisp_return_t begin_operation(struct blisp_session* session,
                                      const struct blisp_callbacks** previous) {
  if (session == NULL) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  session->device.error_code = 0;
  if (!session->is_prepared) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  *previous = blisp_context_swap(&session->callbacks);
  if (blisp_is_cancelled()) {
    blisp_context_swap(*previous);
    return BLISP_ERR_CANCELLED;
  }
  return BLISP_OK;
}

blisp_return_t blisp_session_read(struct blisp_session* session,
                                  uint32_t address,
                                  uint32_t length_bytes,
                                  blisp_data_callback on_data,
                                  void* on_data_user_data,
                                  bool* verified) {
  const struct blisp_callbacks* previous;
  blisp_return_t ret = begin_operation(session, &previous);
  if (ret != BLISP_OK) {
    return ret;
  }
  if (on_data == NULL || verified == NULL) {
    ret = BLISP_ERR_INVALID_COMMAND;
  } else {
    blisp_log(BLISP_LOG_INFO, "Reading %" PRIu32 " bytes at 0x%08" PRIX32 "...",
              length_bytes, address);
    ret = (blisp_return_t)blisp_easy_flash_read_callback(
        &session->device, address, length_bytes, on_data, on_data_user_data,
        NULL);
  }
  if (ret == BLISP_OK) {
    *verified = session->device.chip->xip_sha256_available;
  }
  blisp_context_swap(previous);
  return ret;
}

blisp_return_t blisp_session_write(struct blisp_session* session,
                                   uint32_t address,
                                   const uint8_t* data,
                                   uint32_t length_bytes,
                                   bool* verified) {
  const struct blisp_callbacks* previous;
  blisp_return_t ret = begin_operation(session, &previous);
  if (ret != BLISP_OK) {
    return ret;
  }
  if (data == NULL || verified == NULL) {
    ret = BLISP_ERR_INVALID_COMMAND;
  } else {
    blisp_log(BLISP_LOG_INFO, "Writing the data...");
    ret = blisp_program_flash(&session->device, data, address, length_bytes,
                              BLISP_STAGE_WRITE, NULL);
  }
  if (ret == BLISP_OK) {
    *verified = session->device.chip->xip_sha256_available;
  }
  blisp_context_swap(previous);
  return ret;
}

// Both ranges must have passed blisp_check_flash_range.
static bool share_erase_sector(const struct blisp_flash_range* a,
                               const struct blisp_flash_range* b,
                               uint32_t sector_size) {
  uint32_t a_last = a->address + (a->length_bytes - 1);
  uint32_t b_last = b->address + (b->length_bytes - 1);
  return a->address / sector_size <= b_last / sector_size &&
         b->address / sector_size <= a_last / sector_size;
}

static blisp_return_t check_layout(const struct blisp_device* device,
                                   const struct blisp_firmware_layout* layout) {
  blisp_return_t ret = blisp_check_flash_range(device, layout->payload.address,
                                               layout->payload.length_bytes);
  if (ret != BLISP_OK || layout->header.length_bytes == 0) {
    return ret;
  }
  ret = blisp_check_flash_range(device, layout->header.address,
                                layout->header.length_bytes);
  if (ret != BLISP_OK) {
    return ret;
  }
  // Erasing for the payload would destroy the header written before it.
  if (share_erase_sector(&layout->header, &layout->payload,
                         device->sector_size_bytes)) {
    blisp_log(BLISP_LOG_ERROR,
              "Boot header and firmware share an erase sector.");
    return BLISP_ERR_FLASH_CONFIG;
  }
  return BLISP_OK;
}

static blisp_return_t program_range(struct blisp_device* device,
                                    const char* name,
                                    const uint8_t* data,
                                    const struct blisp_flash_range* range,
                                    blisp_stage_t stage) {
  blisp_log(BLISP_LOG_INFO,
            "Flashing the %s, %" PRIu32 " bytes @ 0x%08" PRIx32 "...", name,
            range->length_bytes, range->address);
  blisp_return_t ret = blisp_program_flash(device, data, range->address,
                                           range->length_bytes, stage, NULL);
  if (ret != BLISP_OK && ret != BLISP_ERR_CANCELLED) {
    blisp_log(BLISP_LOG_ERROR,
              "Failed to write the %s, %" PRIu32 " bytes @ 0x%08" PRIx32
              ", ret: %d",
              name, range->length_bytes, range->address, ret);
  }
  return ret;
}

static blisp_return_t write_firmware(struct blisp_device* device,
                                     const struct blisp_firmware* firmware) {
  if (blisp_firmware_get_chip(firmware) != device->chip->type) {
    blisp_log(BLISP_LOG_ERROR, "The firmware was not loaded for the %s.",
              device->chip->type_str);
    return BLISP_ERR_INVALID_CHIP_TYPE;
  }
  const struct blisp_firmware_layout layout =
      blisp_firmware_get_layout(firmware);
  const uint8_t* header = blisp_firmware_get_header(firmware);
  const uint8_t* payload = blisp_firmware_get_payload(firmware);
  const bool has_header = layout.header.length_bytes != 0;
  if (payload == NULL || (has_header && header == NULL)) {
    return BLISP_ERR_INVALID_COMMAND;
  }

  blisp_return_t ret = check_layout(device, &layout);
  if (ret == BLISP_OK && has_header) {
    ret = program_range(device, "boot header", header, &layout.header,
                        BLISP_STAGE_BOOT_HEADER);
  }
  if (ret == BLISP_OK) {
    ret = program_range(device, "firmware", payload, &layout.payload,
                        BLISP_STAGE_WRITE);
  }
  return ret;
}

blisp_return_t blisp_session_write_firmware(
    struct blisp_session* session,
    const struct blisp_firmware* firmware,
    bool* verified) {
  const struct blisp_callbacks* previous;
  blisp_return_t ret = begin_operation(session, &previous);
  if (ret != BLISP_OK) {
    return ret;
  }
  ret = firmware == NULL || verified == NULL
            ? BLISP_ERR_INVALID_COMMAND
            : write_firmware(&session->device, firmware);
  if (ret == BLISP_OK) {
    *verified = session->device.chip->xip_sha256_available;
  }
  blisp_context_swap(previous);
  return ret;
}

static void log_erase_result(blisp_return_t ret) {
  if (ret == BLISP_OK) {
    blisp_log(BLISP_LOG_INFO, "Erase complete!");
  } else {
    blisp_log(BLISP_LOG_ERROR, "Failed to erase, ret: %d", ret);
  }
}

blisp_return_t blisp_session_erase_range(struct blisp_session* session,
                                         uint32_t address,
                                         uint32_t length_bytes) {
  const struct blisp_callbacks* previous;
  blisp_return_t ret = begin_operation(session, &previous);
  if (ret != BLISP_OK) {
    return ret;
  }
  // A valid range is not empty and its last byte fits in 32 bits.
  ret = blisp_check_flash_range(&session->device, address, length_bytes);
  if (ret == BLISP_OK) {
    blisp_log(BLISP_LOG_INFO, "Erasing %" PRIu32 " bytes at 0x%08" PRIX32 "...",
              length_bytes, address);
    ret = blisp_device_flash_erase(&session->device, address,
                                   address + (length_bytes - 1));
    log_erase_result(ret);
  }
  blisp_context_swap(previous);
  return ret;
}

blisp_return_t blisp_session_erase_chip(struct blisp_session* session) {
  const struct blisp_callbacks* previous;
  blisp_return_t ret = begin_operation(session, &previous);
  if (ret != BLISP_OK) {
    return ret;
  }
  blisp_log(BLISP_LOG_INFO,
            "Performing a chip erase, this might take a while...");
  ret = blisp_device_chip_erase(&session->device);
  log_erase_result(ret);
  blisp_context_swap(previous);
  return ret;
}

blisp_return_t blisp_session_reset(struct blisp_session* session) {
  const struct blisp_callbacks* previous;
  blisp_return_t ret = begin_operation(session, &previous);
  if (ret != BLISP_OK) {
    return ret;
  }
  blisp_log(BLISP_LOG_INFO, "Resetting the chip.");
  ret = blisp_device_reset(&session->device);
  if (ret == BLISP_OK) {
    session->is_prepared = false;
  } else {
    blisp_log(BLISP_LOG_ERROR, "Failed to reset chip, ret: %d", ret);
  }
  blisp_context_swap(previous);
  return ret;
}

uint16_t blisp_session_get_error_code(const struct blisp_session* session) {
  return session != NULL ? session->device.error_code : 0;
}

void blisp_session_close(struct blisp_session* session) {
  if (session == NULL) {
    return;
  }
  const struct blisp_callbacks* previous =
      blisp_context_swap(&session->callbacks);
  blisp_device_close(&session->device);
  blisp_context_swap(previous);
  free(session);
}
