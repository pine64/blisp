// SPDX-License-Identifier: MIT
#include "flash_layout.h"
#include <blisp_util.h>
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

// flashoffset in the generated struct bfl_boot_header
#define BL60X_BL70X_CODE_OFFSET 0x2000

// LP image offset from SDK examples/bl808_triplecore/flash_prog_cfg.ini.
#define BL808_LP_IMAGE_OFFSET 0x20000

// Unprocessed fields in bsp/board/bl808dk/fw_header.c.
#define BL808_SDK_SENTINEL 0xDEADBEEF
#define BL808_SDK_IMAGE_LENGTH 0x10000

static bool set_region(flash_region_t* region,
                       uint64_t address,
                       uint64_t length) {
  if (length > UINT32_MAX || address > UINT32_MAX - (length - 1)) {
    return false;
  }
  region->address = (uint32_t)address;
  region->length = (uint32_t)length;
  region->erase_end = (uint32_t)(address + length - 1);
  return true;
}

// The BL808 linker places the header below the XIP base and code at the
// base (SDK bsp/board/bl808dk/bl808_flash_m0.ld). Preserve raw flash offsets.
static uint64_t bl808_flash_offset(const struct blisp_chip* chip,
                                   uint64_t file_address,
                                   uint32_t group_image_offset) {
  uint64_t end_of_header = file_address + group_image_offset;
  return end_of_header < chip->flash_map_address
             ? file_address
             : end_of_header - chip->flash_map_address;
}

// Bouffalo headers share the BFNP and FCFG offsets across chip families.
static bool has_boot_header(const parsed_firmware_file_t* image) {
  return image->payload_length >= 4 && memcmp(image->payload, "BFNP", 4) == 0;
}

static bool has_flash_config(const parsed_firmware_file_t* image) {
  const size_t offset = offsetof(struct bfl_boot_header, flashCfg);
  return image->payload_length >= offset + 4 &&
         memcmp(image->payload + offset, "FCFG", 4) == 0;
}

// Recognise the unsigned SDK template by its length, flags and placeholders.
// A processed image can also be 64 KiB, so length alone is ambiguous.
static bool has_sdk_placeholder(const struct bl808_bootheader_t* header) {
  const struct bl808_boot_basic_cfg_t* cfg = &header->basic_cfg;
  return cfg->img_len_cnt == BL808_SDK_IMAGE_LENGTH && cfg->sign_type == 0 &&
         cfg->hash_ignore && cfg->hash[0] == BL808_SDK_SENTINEL &&
         cfg->crc_ignore && header->crc32 == BL808_SDK_SENTINEL;
}

static flash_layout_result_t plan_existing_header(
    const struct blisp_chip* chip,
    const parsed_firmware_file_t* image,
    flash_layout_t* layout) {
  bool bl808 = chip->type == BLISP_CHIP_BL808;
  size_t header_size = bl808 ? sizeof(struct bl808_bootheader_t)
                             : sizeof(struct bfl_boot_header);
  if (image->payload_length < header_size) {
    return FLASH_LAYOUT_HEADER_WITHOUT_CODE;
  }
  if (!has_flash_config(image)) {
    return FLASH_LAYOUT_HEADER_INVALID;
  }

  uint64_t address = image->payload_address;
  uint32_t code_offset;
  uint32_t required_bytes = 1;
  if (bl808) {
    struct bl808_bootheader_t header;
    memcpy(&header, image->payload, sizeof(header));
    // The BL808 clock CRC overlaps the BL60x/70x entry point. Check it before
    // interpreting the longer header.
    const struct bl808_boot_clk_cfg_t* clock = &header.clk_cfg;
    if (memcmp(&clock->magiccode, "PCFG", 4) != 0 ||
        (clock->crc32 != BL808_SDK_SENTINEL &&
         clock->crc32 != crc32_calculate(&clock->cfg, sizeof(clock->cfg)))) {
      return FLASH_LAYOUT_HEADER_INVALID;
    }
    // SDK boot2_isp/port/bl808/bflb_port_boot2.c rejects a zero img_len_cnt.
    if (header.basic_cfg.img_len_cnt == 0) {
      return FLASH_LAYOUT_HEADER_INVALID;
    }
    if (header.basic_cfg.no_segment && !has_sdk_placeholder(&header)) {
      required_bytes = header.basic_cfg.img_len_cnt;
    }
    code_offset = header.basic_cfg.group_image_offset;
    address = bl808_flash_offset(chip, image->file_address, code_offset);
    if (address != 0 && address != BL808_LP_IMAGE_OFFSET) {
      return FLASH_LAYOUT_HEADER_MISPLACED;
    }
  } else {
    struct bfl_boot_header header;
    memcpy(&header, image->payload, sizeof(header));
    // blisp leaves the legacy clock tag unset. The reserved bootcfg bits
    // overlap BL808 clock settings and help distinguish the two formats.
    if ((memcmp(header.clkCfg.magiccode, "PCFG", 4) != 0 &&
         memcmp(header.clkCfg.magiccode, "\0\0\0\0", 4) != 0) ||
        header.bootcfg.bval.rsvd19_31 != 0) {
      return FLASH_LAYOUT_HEADER_INVALID;
    }
    code_offset = header.flashoffset;
  }
  if (code_offset < header_size) {
    return FLASH_LAYOUT_HEADER_INVALID;
  }
  if (code_offset > image->payload_length ||
      required_bytes > image->payload_length - code_offset) {
    return FLASH_LAYOUT_HEADER_WITHOUT_CODE;
  }
  return set_region(&layout->payload, address, image->payload_length)
             ? FLASH_LAYOUT_OK
             : FLASH_LAYOUT_OUT_OF_RANGE;
}

static flash_layout_result_t plan_bl808_without_header(
    const struct blisp_chip* chip,
    const parsed_firmware_file_t* image,
    flash_layout_t* layout) {
  uint32_t code_offset = bl808_header.basic_cfg.group_image_offset;
  // Raw binaries have no load address.
  if (image->file_address != 0 &&
      bl808_flash_offset(chip, image->file_address, code_offset) !=
          code_offset) {
    return FLASH_LAYOUT_HEADER_MISSING;
  }
  layout->generated_header = BOOT_HEADER_BL808;
  set_region(&layout->header, 0, sizeof(struct bl808_bootheader_t));
  return set_region(&layout->payload, code_offset, image->payload_length)
             ? FLASH_LAYOUT_OK
             : FLASH_LAYOUT_OUT_OF_RANGE;
}

flash_layout_result_t plan_flash_layout(const struct blisp_chip* chip,
                                        const parsed_firmware_file_t* image,
                                        flash_layout_t* layout) {
  memset(layout, 0, sizeof(*layout));
  layout->generated_header = BOOT_HEADER_NONE;

  if (image->payload == NULL || image->payload_length == 0) {
    return FLASH_LAYOUT_EMPTY;
  }
  if (image->file_address > UINT32_MAX || image->payload_length > UINT32_MAX) {
    return FLASH_LAYOUT_OUT_OF_RANGE;
  }
  if (has_boot_header(image)) {
    return plan_existing_header(chip, image, layout);
  }
  // Do not prepend a second header to an image with damaged boot magic.
  const size_t clock_offset = offsetof(struct bfl_boot_header, clkCfg);
  if (has_flash_config(image) ||
      (image->payload_length >= clock_offset + 4 &&
       memcmp(image->payload + clock_offset, "PCFG", 4) == 0)) {
    return FLASH_LAYOUT_HEADER_INVALID;
  }
  if (chip->type == BLISP_CHIP_BL808) {
    return plan_bl808_without_header(chip, image, layout);
  }
  uint64_t address = image->payload_address;
  if (address == 0) {
    layout->generated_header = BOOT_HEADER_BL60X_BL70X;
    set_region(&layout->header, 0, sizeof(struct bfl_boot_header));
    address = BL60X_BL70X_CODE_OFFSET;
  }
  return set_region(&layout->payload, address, image->payload_length)
             ? FLASH_LAYOUT_OK
             : FLASH_LAYOUT_OUT_OF_RANGE;
}

const char* describe_flash_layout_result(flash_layout_result_t result) {
  switch (result) {
    case FLASH_LAYOUT_OK:
      return "no error";
    case FLASH_LAYOUT_EMPTY:
      return "it contains no data";
    case FLASH_LAYOUT_OUT_OF_RANGE:
      return "it extends past the end of the 32-bit flash address range";
    case FLASH_LAYOUT_HEADER_WITHOUT_CODE:
      return "its boot header or the code it declares is truncated";
    case FLASH_LAYOUT_HEADER_MISPLACED:
      return "its boot header belongs neither at the start of flash nor at the "
             "start of the LP core's image";
    case FLASH_LAYOUT_HEADER_INVALID:
      return "its boot header has invalid configuration fields or code offset";
    case FLASH_LAYOUT_HEADER_MISSING:
      return "it has no boot header and does not start at the beginning of the "
             "code region";
  }
  return "unknown error";
}

void build_bl808_boot_header(struct bl808_bootheader_t* header,
                             uint32_t code_length) {
  *header = bl808_header;
  header->basic_cfg.img_len_cnt = code_length;
  fill_crcs(header);
}
