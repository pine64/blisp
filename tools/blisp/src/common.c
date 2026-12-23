// SPDX-License-Identifier: MIT
#include "common.h"
#include <argtable3.h>
#include <blisp.h>
#include <inttypes.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "blisp_bl808_flash.h"
#include "blisp_easy.h"
#include "blisp_struct.h"
#include "blisp_util.h"
#include "error_codes.h"
#include "flash_config_file.h"
#include "util.h"

#define BYTES_PER_KIB 1024

void blisp_common_progress_callback(uint32_t current_value,
                                    uint32_t max_value) {
  printf("%" PRIu32 "b / %u (%.2f%%)\n", current_value, max_value,
         (((float)current_value / (float)max_value) * 100.0f));
}

blisp_return_t blisp_common_init_device(struct blisp_device* device,
                                        struct arg_str* port_name,
                                        struct arg_str* chip_type,
                                        uint32_t baudrate) {
  if (chip_type->count == 0) {
    fprintf(stderr, "Chip type is invalid.\n");
    return BLISP_ERR_INVALID_CHIP_TYPE;
  }

  struct blisp_chip* chip = NULL;

  if (strcmp(chip_type->sval[0], "bl70x") == 0) {
    chip = &blisp_chip_bl70x;
  } else if (strcmp(chip_type->sval[0], "bl60x") == 0) {
    chip = &blisp_chip_bl60x;
  } else if (strcmp(chip_type->sval[0], "bl808") == 0) {
    chip = &blisp_chip_bl808;
  } else {
    fprintf(stderr, "Chip type is invalid.\n");
    return BLISP_ERR_INVALID_CHIP_TYPE;
  }

  blisp_return_t ret;
  ret = blisp_device_init(device, chip);
  if (ret != BLISP_OK) {
    fprintf(stderr, "Failed to init device, ret: %d\n", ret);
    return ret;
  }
  ret = blisp_device_open(device,
                          port_name->count == 1 ? port_name->sval[0] : NULL,
                          baudrate);
  if (ret != BLISP_OK) {
    if (ret == BLISP_ERR_DEVICE_NOT_FOUND) {
      fprintf(stderr, "Device not found\n");
    } else {
      fprintf(stderr, "Failed to open device, ret: %d\n", ret);
    }
    return ret;
  }

  return BLISP_OK;
}

static blisp_return_t prepare_bl808_flash(
    struct blisp_device* device,
    const struct blisp_boot_info* boot_info,
    const struct bl808_spi_flash_cfg_t* user_cfg,
    bool allow_default) {
  printf("Setting clock parameters ...\n");
  blisp_return_t ret =
      bl808_load_clock_para(device, true, device->current_baud_rate);
  if (ret != BLISP_OK) {
    fprintf(stderr, "Failed to set clock parameters, ret: %d\n", ret);
    return ret;
  }

  printf("Detecting flash ...\n");
  struct bl808_flash_info flash_info;
  ret = bl808_flash_detect(device, boot_info->sw_usage_0, &flash_info);
  if (ret != BLISP_OK) {
    fprintf(stderr, "Failed to detect the flash, ret: %d\n", ret);
    return ret;
  }
  printf("Flash pin setting: 0x%02X, JEDEC ID: %02x%02x%02x, capacity: ",
         flash_info.pin_cfg, flash_info.jedec_id[0], flash_info.jedec_id[1],
         flash_info.jedec_id[2]);
  if (flash_info.capacity != 0) {
    printf("%" PRIu32 " KiB\n", flash_info.capacity / BYTES_PER_KIB);
  } else {
    printf("unknown\n");
  }

  printf("Setting flash parameters ...\n");
  ret = bl808_flash_configure(device, &flash_info, user_cfg, allow_default);
  if (ret != BLISP_OK) {
    fprintf(stderr, "Failed to set flash parameters, ret: %d\n", ret);
    if (ret == BLISP_ERR_FLASH_CONFIG && !user_cfg) {
      fprintf(stderr, "Use --flash-config <file> or "
                      "--allow-default-flash-config.\n");
    }
  }
  return ret;
}

static blisp_return_t detect_loader_flash(struct blisp_device* device) {
  uint8_t id[BLISP_JEDEC_ID_SIZE];
  blisp_return_t ret = blisp_device_read_jedec_id(device, id);
  if (ret != BLISP_OK) {
    fprintf(stderr, "Cannot identify %s flash, ret: %d\n",
            device->chip->type_str, ret);
  }
  return ret;
}

blisp_return_t blisp_common_prepare_flash(struct blisp_device* device,
                                          const char* flash_config_path,
                                          bool allow_default) {
  blisp_return_t ret = 0;
  struct bl808_spi_flash_cfg_t user_cfg;

  if (allow_default &&
      (flash_config_path || device->chip->type != BLISP_CHIP_BL808)) {
    fprintf(stderr, "--allow-default-flash-config requires bl808 and cannot "
                    "be combined with --flash-config.\n");
    return BLISP_ERR_FLASH_CONFIG;
  }
  if (flash_config_path != NULL) {
    if (device->chip->type != BLISP_CHIP_BL808) {
      fprintf(stderr,
              "Flash config file %s can't be used: flash config files are only "
              "supported for the bl808, not for the %s.\n",
              flash_config_path, device->chip->type_str);
      return BLISP_ERR_INVALID_CHIP_TYPE;
    }
    ret = flash_config_file_parse(flash_config_path, &user_cfg);
    if (ret != BLISP_OK) {
      return ret;
    }
    printf("Using flash config file %s\n", flash_config_path);
  }

  uint32_t previous_timeout;
  struct blisp_boot_info boot_info;

  // An active loader expects a command, not another sync sequence.
  previous_timeout = device->serial_timeout;
  device->serial_timeout = 500;
  printf("Testing if we can skip the handshake...\n");
  ret = blisp_device_get_boot_info(device, &boot_info);
  device->serial_timeout = previous_timeout;

  if (ret == BLISP_OK) {
    printf("Skipping handshake!\n");
  } else {
    printf("We can't; ignore the previous error.\n");
    printf("Sending a handshake...\n");
    ret = blisp_device_handshake(device, false);
    if (ret != BLISP_OK) {
      fprintf(stderr, "Failed to handshake with device, ret: %d\n", ret);
      return ret;
    }

    printf("Handshake successful!\nGetting chip info...\n");
    ret = blisp_device_get_boot_info(device, &boot_info);
    if (ret != BLISP_OK) {
      fprintf(stderr, "Failed to get boot info, ret: %d\n", ret);
      return ret;
    }
  }

  if (device->chip->type == BLISP_CHIP_BL70X) {
    printf(
        "BootROM version %d.%d.%d.%d, ChipID: "
        "%02X%02X%02X%02X%02X%02X%02X%02X\n",
        boot_info.boot_rom_version[0], boot_info.boot_rom_version[1],
        boot_info.boot_rom_version[2], boot_info.boot_rom_version[3],
        boot_info.chip_id[0], boot_info.chip_id[1], boot_info.chip_id[2],
        boot_info.chip_id[3], boot_info.chip_id[4], boot_info.chip_id[5],
        boot_info.chip_id[6], boot_info.chip_id[7]);
  } else {
    printf(
        "BootROM version %d.%d.%d.%d, ChipID: "
        "%02X%02X%02X%02X%02X%02X\n",
        boot_info.boot_rom_version[0], boot_info.boot_rom_version[1],
        boot_info.boot_rom_version[2], boot_info.boot_rom_version[3],
        boot_info.chip_id[0], boot_info.chip_id[1], boot_info.chip_id[2],
        boot_info.chip_id[3], boot_info.chip_id[4], boot_info.chip_id[5]);
  }

  if (device->chip->type == BLISP_CHIP_BL808) {
    ret = prepare_bl808_flash(device, &boot_info,
                              flash_config_path != NULL ? &user_cfg : NULL,
                              allow_default);
    if (ret != BLISP_OK) {
      return ret;
    }
  }

  if (device->chip->load_eflash_loader == NULL) {
    return BLISP_OK;
  }

  if (boot_info.boot_rom_version[0] == 255 &&
      boot_info.boot_rom_version[1] == 255 &&
      boot_info.boot_rom_version[2] == 255 &&
      boot_info.boot_rom_version[3] == 255) {
    printf("Device already in eflash_loader.\n");
    return detect_loader_flash(device);
  }

  uint8_t* eflash_loader_buffer = NULL;
  // TODO: Error check
  int64_t eflash_loader_buffer_length =
      device->chip->load_eflash_loader(0, &eflash_loader_buffer);

  struct blisp_easy_transport eflash_loader_transport =
      blisp_easy_transport_new_from_memory(eflash_loader_buffer,
                                           eflash_loader_buffer_length);

  ret = blisp_easy_load_ram_app(device, &eflash_loader_transport,
                                blisp_common_progress_callback);

  if (ret != BLISP_OK) {
    fprintf(stderr, "Failed to load eflash_loader, ret: %d\n", ret);

    goto exit1;
  }

  free(eflash_loader_buffer);
  eflash_loader_buffer = NULL;

  ret = blisp_device_check_image(device);
  if (ret != 0) {
    fprintf(stderr, "Failed to check image, ret: %d\n", ret);
    goto exit1;
  }

  ret = blisp_device_run_image(device);
  if (ret != BLISP_OK) {
    fprintf(stderr, "Failed to run image, ret: %d\n", ret);
    goto exit1;
  }

  printf("Sending a handshake...\n");
  ret = blisp_device_handshake(device, true);
  if (ret != BLISP_OK) {
    fprintf(stderr, "Failed to handshake with device, ret: %d\n", ret);
    goto exit1;
  }
  printf("Handshake with eflash_loader successful.\n");
  ret = detect_loader_flash(device);
exit1:
  if (eflash_loader_buffer != NULL)
    free(eflash_loader_buffer);

  return ret;
}
