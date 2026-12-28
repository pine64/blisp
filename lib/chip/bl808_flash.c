// SPDX-License-Identifier: MIT
#include <stdbool.h>
#include <stddef.h>
#include <string.h>
#include "../blisp_context.h"
#include "../blisp_protocol.h"
#include "bl808_flash_table.h"
#include "blisp_bl808_flash.h"
#include "blisp_struct.h"
#include "blisp_util.h"

// sf_pin_cfg: SDK examples/boot2_isp/port/bl808/bflb_port_boot2.h, bits 18:14.
#define SW_USAGE_0_SF_PIN_CFG_SHIFT 14
#define SW_USAGE_0_SF_PIN_CFG_MASK 0x1F

// BL808 pin selections: SDK drivers/lhal/src/flash/bflb_sf_ctrl.h.
enum sf_pin_cfg {
  SF_IO_EMB_SWAP_IO0_IO3 = 0x00,
  SF_IO_EMB_SWAP_DUAL_IO0_IO3 = 0x01,
  SF_IO_EMB_SWAP_NONE = 0x02,
  SF_IO_EMB_SWAP_NONE_DUAL_IO0 = 0x03,
  SF_IO_EXT_SF2 = 0x04,  // External flash on GPIO34-39
  SF_IO_EMB_SWAP_IO0_IO3_AND_EXT_SF2 = 0x14,
  SF_IO_EMB_SWAP_DUAL_IO0_IO3_AND_EXT_SF2 = 0x15,
  SF_IO_EMB_SWAP_NONE_AND_EXT_SF2 = 0x16,
  SF_IO_EMB_SWAP_NONE_DUAL_IO0_AND_EXT_SF2 = 0x17,
};

// Fallback order after the eFuse selection: external SF2 first, then the
// remaining layouts from SDK bflb_sf_cfg_flash_identify.
static const uint8_t pin_cfgs[] = {
    SF_IO_EXT_SF2,
    SF_IO_EMB_SWAP_IO0_IO3,
    SF_IO_EMB_SWAP_DUAL_IO0_IO3,
    SF_IO_EMB_SWAP_NONE,
    SF_IO_EMB_SWAP_NONE_DUAL_IO0,
    SF_IO_EMB_SWAP_IO0_IO3_AND_EXT_SF2,
    SF_IO_EMB_SWAP_DUAL_IO0_IO3_AND_EXT_SF2,
    SF_IO_EMB_SWAP_NONE_AND_EXT_SF2,
    SF_IO_EMB_SWAP_NONE_DUAL_IO0_AND_EXT_SF2,
};
#define PIN_CFG_COUNT (sizeof(pin_cfgs) / sizeof(pin_cfgs[0]))

// Flash Cube chips/bl808/eflash_loader/eflash_loader_cfg.conf [FLASH_CFG].
// The four-byte interface prefix precedes the optional flash parameters.
#define FLASH_INTERFACE_SIZE 4
#define FLASH_CLOCK_CFG 0x41  // Bits [7:4]: clock source BCLK, [3:0]: divider 1
#define FLASH_IO_MODE 1       // Dual output
#define FLASH_CLOCK_DELAY 0   // 0.5T

static_assert(sizeof(struct bl808_spi_flash_cfg_t) == 84,
              "BL808 flash parameter struct size mismatch");

// Opt-in Winbond fallback from a Flash Cube programming trace.
static const struct bl808_spi_flash_cfg_t default_flash_cfg = {
    .ioMode = 0x04,
    .cReadSupport = 0x01,
    .clkDelay = 0,
    .clkInvert = 0,
    .resetEnCmd = 0x66,
    .resetCmd = 0x99,
    .resetCreadCmd = 0xff,
    .resetCreadCmdSize = 0x03,
    .jedecIdCmd = 0x9f,
    .jedecIdCmdDmyClk = 0,
    .enter32BitsAddrCmd = 0xb7,
    .exit32BitsAddrCmd = 0xe9,
    .sectorSize = 0x04,
    .mid = 0xef,
    .pageSize = 0x100,
    .chipEraseCmd = 0xc7,
    .sectorEraseCmd = 0x20,
    .blk32EraseCmd = 0x52,
    .blk64EraseCmd = 0xd8,
    .writeEnableCmd = 0x06,
    .pageProgramCmd = 0x02,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .fastReadCmd = 0x0b,
    .frDmyClk = 0x01,
    .qpiFastReadCmd = 0x0b,
    .qpiFrDmyClk = 0x01,
    .fastReadDoCmd = 0x3b,
    .frDoDmyClk = 0x01,
    .fastReadDioCmd = 0xbb,
    .frDioDmyClk = 0,
    .fastReadQoCmd = 0x6b,
    .frQoDmyClk = 0x01,
    .fastReadQioCmd = 0xeb,
    .frQioDmyClk = 0x02,
    .qpiFastReadQioCmd = 0xeb,
    .qpiFrQioDmyClk = 0x02,
    .qpiPageProgramCmd = 0x02,
    .writeVregEnableCmd = 0x50,
    .wrEnableIndex = 0,
    .qeIndex = 0x01,
    .busyIndex = 0,
    .wrEnableBit = 0x01,
    .qeBit = 0x01,
    .busyBit = 0,
    .wrEnableWriteRegLen = 0x02,
    .wrEnableReadRegLen = 0x01,
    .qeWriteRegLen = 0x01,
    .qeReadRegLen = 0x01,
    .releasePowerDown = 0xab,
    .busyReadRegLen = 0x01,
    .readRegCmd[0] = 0x05,
    .readRegCmd[1] = 0x35,
    .readRegCmd[2] = 0,
    .readRegCmd[3] = 0,
    .writeRegCmd[0] = 0x01,
    .writeRegCmd[1] = 0x31,
    .writeRegCmd[2] = 0,
    .writeRegCmd[3] = 0,
    .enterQpi = 0x38,
    .exitQpi = 0xff,
    .cReadMode = 0xa0,
    .cRExit = 0xff,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 0x03,
    .burstWrapDataMode = 0x02,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 0x03,
    .deBurstWrapDataMode = 0x02,
    .deBurstWrapData = 0xf0,
    .timeEsector = 0x12c,
    .timeE32k = 0x4b0,
    .timeE64k = 0x4b0,
    .timePagePgm = 0x05,
    .timeCe = 0x80e8,
    .pdDelay = 0x03,
    .qeData = 0,
};

static bool is_valid_pin_cfg(uint8_t pin_cfg) {
  for (size_t i = 0; i < PIN_CFG_COUNT; i++) {
    if (pin_cfgs[i] == pin_cfg) {
      return true;
    }
  }
  return false;
}

// The JEDEC probe sends only the interface prefix.
static blisp_return_t set_flash_para(struct blisp_device* device,
                                     uint8_t pin_cfg,
                                     const struct bl808_spi_flash_cfg_t* cfg) {
  uint8_t payload[FLASH_INTERFACE_SIZE + sizeof(*cfg)] = {
      pin_cfg, FLASH_CLOCK_CFG, FLASH_IO_MODE, FLASH_CLOCK_DELAY};
  uint16_t payload_size = FLASH_INTERFACE_SIZE;
  if (cfg != NULL) {
    memcpy(&payload[FLASH_INTERFACE_SIZE], cfg, sizeof(*cfg));
    payload_size = sizeof(payload);
  }

  blisp_return_t ret = blisp_send_command(device, BLISP_CMD_FLASH_SET_PARA,
                                          payload, payload_size, true);
  if (ret == BLISP_OK) {
    ret = blisp_receive_response(device, false);
  }
  if (ret != BLISP_OK) {
    blisp_dlog(
        "Failed to set the flash parameters for pin setting 0x%02X, "
        "ret: %d",
        pin_cfg, ret);
  }
  return ret;
}

blisp_return_t bl808_flash_detect(struct blisp_device* device,
                                  uint32_t sw_usage_0,
                                  struct bl808_flash_info* info) {
  uint8_t candidates[1 + PIN_CFG_COUNT];
  size_t candidate_count = 0;

  uint8_t efuse_pin_cfg =
      (sw_usage_0 >> SW_USAGE_0_SF_PIN_CFG_SHIFT) & SW_USAGE_0_SF_PIN_CFG_MASK;
  if (is_valid_pin_cfg(efuse_pin_cfg)) {
    candidates[candidate_count++] = efuse_pin_cfg;
  } else {
    blisp_dlog("Ignoring invalid flash pin setting 0x%02X from the efuses",
               efuse_pin_cfg);
  }
  for (size_t i = 0; i < PIN_CFG_COUNT; i++) {
    if (pin_cfgs[i] != efuse_pin_cfg) {
      candidates[candidate_count++] = pin_cfgs[i];
    }
  }

  for (size_t i = 0; i < candidate_count; i++) {
    if (blisp_is_cancelled()) {
      return BLISP_ERR_CANCELLED;
    }
    uint8_t jedec_id[BL808_JEDEC_ID_SIZE];
    blisp_return_t ret = set_flash_para(device, candidates[i], NULL);
    if (ret != BLISP_OK) {
      return ret;
    }
    ret = blisp_device_read_jedec_id(device, jedec_id);
    if (ret == BLISP_ERR_DEVICE_NOT_FOUND) {
      blisp_dlog("No flash on pin setting 0x%02X", candidates[i]);
      continue;
    }
    if (ret != BLISP_OK) {
      return ret;
    }
    info->pin_cfg = candidates[i];
    memcpy(info->jedec_id, jedec_id, sizeof(jedec_id));
    info->capacity = device->flash_limit_bytes <= UINT32_MAX
                         ? (uint32_t)device->flash_limit_bytes
                         : 0;
    return BLISP_OK;
  }

  blisp_dlog("No flash answered on any of the %zu BL808 flash pin settings",
             candidate_count);
  return BLISP_ERR_DEVICE_NOT_FOUND;
}

blisp_return_t bl808_flash_configure(
    struct blisp_device* device,
    const struct bl808_flash_info* info,
    const struct bl808_spi_flash_cfg_t* user_cfg,
    bool allow_default) {
  const uint8_t* jedec_id = info->jedec_id;
  const struct bl808_spi_flash_cfg_t* cfg = user_cfg;

  if (user_cfg != NULL) {
    if (user_cfg->mid != jedec_id[0]) {
      blisp_dlog(
          "Warning: the flash config is for manufacturer ID 0x%02X, but "
          "the detected flash %02x%02x%02x has 0x%02X",
          user_cfg->mid, jedec_id[0], jedec_id[1], jedec_id[2], jedec_id[0]);
    }
  } else {
    cfg = bl808_flash_table_find(jedec_id);
    if (cfg == NULL && !allow_default) {
      blisp_dlog("Unknown flash JEDEC ID %02x%02x%02x; supply a flash config "
                 "or explicitly allow the default",
                 jedec_id[0], jedec_id[1], jedec_id[2]);
      return BLISP_ERR_FLASH_CONFIG;
    }
    if (cfg == NULL) {
      blisp_dlog(
          "Warning: unknown flash with JEDEC ID %02x%02x%02x, using the "
          "default configuration, which may not suit it",
          jedec_id[0], jedec_id[1], jedec_id[2]);
      cfg = &default_flash_cfg;
    }
  }
  if (!cfg->sectorSize || !cfg->pageSize ||
      cfg->pageSize > cfg->sectorSize * 1024u) {
    blisp_dlog("Invalid flash geometry: %u KiB sectors, %u byte pages",
               cfg->sectorSize, cfg->pageSize);
    return BLISP_ERR_FLASH_CONFIG;
  }
  blisp_return_t ret = set_flash_para(device, info->pin_cfg, cfg);
  if (ret == BLISP_OK) {
    device->sector_size_bytes = cfg->sectorSize * 1024u;
    device->page_size_bytes = cfg->pageSize;
    device->sector_erase_ms = cfg->timeEsector;
    // SDK bflb_sflash.c: time_ce bit 15 selects seconds instead of ms.
    device->chip_erase_ms = (cfg->timeCe & 0x8000u)
                                ? (cfg->timeCe & 0x7fffu) * 1000u
                                : cfg->timeCe;
  }
  return ret;
}
