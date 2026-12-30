// SPDX-License-Identifier: MIT

#include <stddef.h>
#include "blisp_easy.h"
#include "blisp_session.h"

const size_t blisp_sys_callbacks_layout[] = {
    sizeof(struct blisp_callbacks),
    offsetof(struct blisp_callbacks, user_data),
    offsetof(struct blisp_callbacks, log),
    offsetof(struct blisp_callbacks, progress),
    offsetof(struct blisp_callbacks, is_cancelled),
};

const size_t blisp_sys_session_options_layout[] = {
    sizeof(struct blisp_session_options),
    offsetof(struct blisp_session_options, chip),
    offsetof(struct blisp_session_options, port_name),
    offsetof(struct blisp_session_options, baud_rate),
    offsetof(struct blisp_session_options, callbacks),
};

const size_t blisp_sys_flash_options_layout[] = {
    sizeof(struct blisp_flash_options),
    offsetof(struct blisp_flash_options, config_name),
    offsetof(struct blisp_flash_options, config_data),
    offsetof(struct blisp_flash_options, config_size_bytes),
    offsetof(struct blisp_flash_options, allow_default),
};

const size_t blisp_sys_session_info_layout[] = {
    sizeof(struct blisp_session_info),
    offsetof(struct blisp_session_info, boot_rom_version),
    offsetof(struct blisp_session_info, boot_rom_version_known),
    offsetof(struct blisp_session_info, chip_id),
    offsetof(struct blisp_session_info, chip_id_size_bytes),
    offsetof(struct blisp_session_info, jedec_id),
    offsetof(struct blisp_session_info, jedec_id_known),
    offsetof(struct blisp_session_info, capacity_bytes),
    offsetof(struct blisp_session_info, sector_size_bytes),
};

const size_t blisp_sys_port_info_layout[] = {
    sizeof(struct blisp_port_info),
    offsetof(struct blisp_port_info, name),
    offsetof(struct blisp_port_info, description),
    offsetof(struct blisp_port_info, has_usb_ids),
    offsetof(struct blisp_port_info, usb_vendor_id),
    offsetof(struct blisp_port_info, usb_product_id),
};

const size_t blisp_sys_firmware_layout_layout[] = {
    sizeof(struct blisp_firmware_layout),
    offsetof(struct blisp_firmware_layout, header),
    offsetof(struct blisp_firmware_layout, payload),
    sizeof(struct blisp_flash_range),
    offsetof(struct blisp_flash_range, address),
    offsetof(struct blisp_flash_range, length_bytes),
};

const size_t blisp_sys_enum_sizes[] = {
    sizeof(blisp_return_t),       sizeof(blisp_log_level_t),
    sizeof(blisp_stage_t),        sizeof(blisp_firmware_format_t),
    sizeof(enum blisp_chip_type),
};

const int blisp_sys_return_codes[] = {
    BLISP_OK,
    BLISP_ERR_UNKNOWN,
    BLISP_ERR_NO_RESPONSE,
    BLISP_ERR_DEVICE_NOT_FOUND,
    BLISP_ERR_CANT_OPEN_DEVICE,
    BLISP_ERR_NO_AUTO_FIND_AVAILABLE,
    BLISP_ERR_PENDING,
    BLISP_ERR_CHIP_ERR,
    BLISP_ERR_INVALID_CHIP_TYPE,
    BLISP_ERR_OUT_OF_MEMORY,
    BLISP_ERR_INVALID_COMMAND,
    BLISP_ERR_CANT_OPEN_FILE,
    BLISP_ERR_NOT_IMPLEMENTED,
    BLISP_ERR_API_ERROR,
    BLISP_ERR_VERIFY_FAILED,
    BLISP_ERR_INVALID_RESPONSE,
    BLISP_ERR_FLASH_CONFIG,
    BLISP_ERR_CANCELLED,
    BLISP_ERR_TIMEOUT,
    BLISP_ERR_INVALID_FILE,
    BLISP_EASY_ERR_TRANSPORT_ERROR,
    BLISP_EASY_ERR_CHECK_IMAGE_FAILED,
};

const int blisp_sys_enum_values[] = {
    BLISP_LOG_ERROR,         BLISP_LOG_WARN,      BLISP_LOG_INFO,
    BLISP_LOG_DEBUG,         BLISP_STAGE_PREPARE, BLISP_STAGE_ERASE,
    BLISP_STAGE_BOOT_HEADER, BLISP_STAGE_WRITE,   BLISP_STAGE_READ,
    BLISP_FIRMWARE_BIN,      BLISP_FIRMWARE_HEX,  BLISP_FIRMWARE_DFU,
    BLISP_CHIP_BL60X,        BLISP_CHIP_BL70X,    BLISP_CHIP_BL606P,
    BLISP_CHIP_BL808,
};
