// SPDX-License-Identifier: MIT
#include "blisp_firmware.h"
#include <stdlib.h>
#include <string.h>
#include "blisp_context.h"
#include "blisp_struct.h"
#include "firmware/firmware_image.h"
#include "firmware/flash_config_file.h"
#include "firmware/flash_layout.h"
#include "firmware/hex_file.h"
#include "firmware/parse_file.h"

struct blisp_firmware {
  enum blisp_chip_type chip;
  struct blisp_firmware_layout layout;
  // Only valid when layout.header is present
  union {
    struct bfl_boot_header bl60x_bl70x;
    struct bl808_bootheader_t bl808;
  } header;
  uint8_t* payload;
  bool has_dfu_suffix;
  struct blisp_dfu_suffix dfu_suffix;
};

static const struct blisp_chip* find_supported_chip(enum blisp_chip_type type) {
  switch (type) {
    case BLISP_CHIP_BL60X:
      return &blisp_chip_bl60x;
    case BLISP_CHIP_BL70X:
      return &blisp_chip_bl70x;
    case BLISP_CHIP_BL808:
      return &blisp_chip_bl808;
    case BLISP_CHIP_BL606P:
      return &blisp_chip_bl606p;
    case BLISP_CHIP_BL61X:
      break;
  }
  return NULL;
}

// Worded to follow "Cannot parse the firmware image: ".
static const char* describe_parse_error(int error) {
  switch (error) {
    case PARSED_ERROR_INVALID_FILETYPE:
      return "unknown file format";
    case PARSED_ERROR_TOO_BIG:
      return "it is larger than the 32-bit flash address range";
    case PARSED_ERROR_OUT_OF_MEMORY:
    case HEX_PARSE_ERROR_OUT_OF_MEMORY:
      return "out of memory";
    case PARSED_ERROR_BAD_DFU:
      return "invalid or unsupported DFU firmware";
    case PARSED_ERROR_BAD_DFU_SUFFIX_LENGTH:
      return "invalid or unsupported DFU suffix length";
    case HEX_PARSE_ERROR_INVALID_FORMAT:
      return "it has a malformed Intel HEX record or no data records";
    case HEX_PARSE_ERROR_CHECKSUM:
      return "an Intel HEX record has the wrong checksum";
    case HEX_PARSE_ERROR_UNSUPPORTED_RECORD:
      return "it has an unsupported Intel HEX record type";
    case HEX_PARSE_ERROR_TOO_LARGE:
      return "its Intel HEX addresses span more than 128 MiB or pass the end "
             "of the 32-bit address range";
  }
  return "unknown error";
}

static blisp_return_t parse_error_to_return(int error) {
  switch (error) {
    case PARSED_ERROR_INVALID_FILETYPE:
      return BLISP_ERR_INVALID_COMMAND;
    case PARSED_ERROR_OUT_OF_MEMORY:
    case HEX_PARSE_ERROR_OUT_OF_MEMORY:
      return BLISP_ERR_OUT_OF_MEMORY;
  }
  return BLISP_ERR_INVALID_FILE;
}

static struct blisp_flash_range range_from_region(
    const flash_region_t* region) {
  return (struct blisp_flash_range){.address = region->address,
                                    .length_bytes = region->length};
}

blisp_return_t blisp_firmware_create(const struct blisp_chip* chip,
                                     parsed_firmware_file_t* image,
                                     flash_layout_result_t* layout_result,
                                     struct blisp_firmware** firmware) {
  *firmware = NULL;
  flash_layout_t layout;
  *layout_result = plan_flash_layout(chip, image, &layout);
  if (*layout_result != FLASH_LAYOUT_OK) {
    return BLISP_ERR_INVALID_FILE;
  }
  struct blisp_firmware* created = calloc(1, sizeof(*created));
  if (created == NULL) {
    blisp_log(BLISP_LOG_ERROR, "Cannot allocate memory for the firmware.");
    return BLISP_ERR_OUT_OF_MEMORY;
  }
  created->chip = chip->type;
  created->layout.header = range_from_region(&layout.header);
  created->layout.payload = range_from_region(&layout.payload);
  switch (layout.generated_header) {
    case BOOT_HEADER_NONE:
      break;
    case BOOT_HEADER_BL60X_BL70X:
      fill_up_boot_header(&created->header.bl60x_bl70x);
      break;
    case BOOT_HEADER_BL808:
      build_bl808_boot_header(&created->header.bl808, chip->type,
                              layout.payload.length);
      break;
  }
  created->has_dfu_suffix = image->has_dfu_suffix;
  created->dfu_suffix = image->dfu_suffix;
  created->payload = image->payload;
  image->payload = NULL;
  *firmware = created;
  return BLISP_OK;
}

static blisp_return_t load_firmware(blisp_firmware_format_t format,
                                    const uint8_t* data,
                                    size_t size_bytes,
                                    enum blisp_chip_type chip_type,
                                    struct blisp_firmware** firmware) {
  const struct blisp_chip* chip = find_supported_chip(chip_type);
  if (chip == NULL) {
    blisp_log(BLISP_LOG_ERROR,
              "Firmware images are only supported for BL60x, BL70x, BL606P and "
              "BL808.");
    return BLISP_ERR_INVALID_CHIP_TYPE;
  }
  if (data == NULL || size_bytes == 0) {
    blisp_log(BLISP_LOG_ERROR, "The firmware image is empty.");
    return BLISP_ERR_INVALID_FILE;
  }
  parsed_firmware_file_t image;
  int parse_result = blisp_parse_firmware_bytes(
      format, data, size_bytes, chip->flash_map_address, &image);
  if (parse_result < 0) {
    blisp_log(BLISP_LOG_ERROR, "Cannot parse the firmware image: %s.",
              describe_parse_error(parse_result));
    return parse_error_to_return(parse_result);
  }
  flash_layout_result_t layout_result;
  blisp_return_t ret =
      blisp_firmware_create(chip, &image, &layout_result, firmware);
  if (ret == BLISP_ERR_INVALID_FILE) {
    blisp_log(BLISP_LOG_ERROR,
              "Cannot flash the firmware image (%zu bytes, start address "
              "0x%08zx): %s.",
              image.payload_length, image.file_address,
              describe_flash_layout_result(layout_result));
  }
  free(image.payload);
  return ret;
}

blisp_return_t blisp_firmware_load(blisp_firmware_format_t format,
                                   const uint8_t* data,
                                   size_t size_bytes,
                                   enum blisp_chip_type chip,
                                   const struct blisp_callbacks* callbacks,
                                   struct blisp_firmware** firmware) {
  if (firmware == NULL) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  *firmware = NULL;
  const struct blisp_callbacks* previous = blisp_context_swap(callbacks);
  blisp_return_t ret = load_firmware(format, data, size_bytes, chip, firmware);
  blisp_context_swap(previous);
  return ret;
}

// bflb-iot-tool 1.10.0 core/bflb_iot_tool.py reserves two sectors for
// boot2 and one for application headers. FW is relative to its active slot;
// other BL808 group images use absolute flash offsets.
#define BOOT2_CODE_OFFSET 0x2000u
#define PARTITION_CODE_OFFSET 0x1000u

blisp_return_t blisp_firmware_place_partition(struct blisp_firmware* firmware,
                                              const char* name,
                                              uint32_t address) {
  if (!firmware || !name || !*name || !firmware->layout.header.length_bytes) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  bool boot2 = strcmp(name, "boot2") == 0;
  uint32_t offset = boot2 ? BOOT2_CODE_OFFSET : PARTITION_CODE_OFFSET;
  struct blisp_flash_range* payload = &firmware->layout.payload;
  if ((uint64_t)address + offset + payload->length_bytes > (UINT64_C(1) << 32)) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  firmware->layout.header.address = address;
  payload->address = address + offset;
  if (blisp_chip_is_bl808_family(find_supported_chip(firmware->chip))) {
    struct bl808_bootheader_t* header = &firmware->header.bl808;
    header->basic_cfg.group_image_offset =
        boot2 || strcmp(name, "fw") == 0 ? offset : payload->address;
    fill_crcs(header);
  } else {
    struct bfl_boot_header* header = &firmware->header.bl60x_bl70x;
    header->flashoffset = strcmp(name, "mfg") == 0 ? address : offset;
    header->segment_info.img_length = payload->length_bytes;
    if (firmware->chip == BLISP_CHIP_BL70X) {
      // Bit 19 is boot2_enable in bflb-iot-tool libs/bl702/bootheader_cfg_keys.py.
      header->bootcfg.bval.rsvd19_31 = boot2;
    }
  }
  return BLISP_OK;
}

struct blisp_firmware_layout blisp_firmware_get_layout(
    const struct blisp_firmware* firmware) {
  return firmware->layout;
}

const uint8_t* blisp_firmware_get_header(
    const struct blisp_firmware* firmware) {
  return firmware->layout.header.length_bytes == 0
             ? NULL
             : (const uint8_t*)&firmware->header;
}

const uint8_t* blisp_firmware_get_payload(
    const struct blisp_firmware* firmware) {
  return firmware->payload;
}

enum blisp_chip_type blisp_firmware_get_chip(
    const struct blisp_firmware* firmware) {
  return firmware->chip;
}

const struct blisp_dfu_suffix* blisp_firmware_get_dfu_suffix(
    const struct blisp_firmware* firmware) {
  return firmware != NULL && firmware->has_dfu_suffix
             ? &firmware->dfu_suffix
             : NULL;
}

void blisp_firmware_free(struct blisp_firmware* firmware) {
  if (firmware != NULL) {
    free(firmware->payload);
    free(firmware);
  }
}

blisp_return_t blisp_flash_config_parse(const char* name,
                                        const uint8_t* data,
                                        size_t size_bytes,
                                        struct bl808_spi_flash_cfg_t* config) {
  static const uint8_t empty[1] = {0};
  if (config == NULL) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  if (data == NULL) {
    data = empty;
    size_bytes = 0;
  }
  return blisp_flash_config_parse_bytes(name != NULL ? name : "flash config",
                                        data, size_bytes, config);
}
