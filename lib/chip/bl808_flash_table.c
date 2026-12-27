/*
 * Some parts of this source code belongs to Bouffalo Labs
 * COPYRIGHT(c) 2020 Bouffalo Lab , License: Apache
 *
 * Ported from Bouffalo SDK drivers/lhal/src/flash/bflb_sf_cfg.c, which carries
 * this notice:
 *
 * COPYRIGHT(c) 2020 Bouffalo Lab
 *
 * Redistribution and use in source and binary forms, with or without
 * modification, are permitted provided that the following conditions are met:
 *   1. Redistributions of source code must retain the above copyright notice,
 *      this list of conditions and the following disclaimer.
 *   2. Redistributions in binary form must reproduce the above copyright
 *      notice, this list of conditions and the following disclaimer in the
 *      documentation and/or other materials provided with the distribution.
 *   3. Neither the name of Bouffalo Lab nor the names of its contributors may
 *      be used to endorse or promote products derived from this software
 *      without specific prior written permission.
 *
 * THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
 * AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
 * IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
 * ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
 * LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
 * CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
 * SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
 * INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
 * CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
 * ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
 * POSSIBILITY OF SUCH DAMAGE.
 */

#include "bl808_flash_table.h"
#include <stddef.h>
#include <string.h>

// Fields shared by the BL808 entries in bflb_sf_cfg.c.
#define COMMON_FLASH_CFG      \
  .clkDelay = 1,              \
  .resetEnCmd = 0x66,         \
  .resetCmd = 0x99,           \
  .resetCreadCmd = 0xff,      \
  .resetCreadCmdSize = 3,     \
  .jedecIdCmd = 0x9f,         \
  .jedecIdCmdDmyClk = 0,      \
  .enter32BitsAddrCmd = 0xb7, \
  .sectorSize = 4,            \
  .pageSize = 256,            \
  .chipEraseCmd = 0xc7,       \
  .sectorEraseCmd = 0x20,     \
  .blk32EraseCmd = 0x52,      \
  .blk64EraseCmd = 0xd8,      \
  .writeEnableCmd = 0x06,     \
  .pageProgramCmd = 0x02,     \
  .fastReadCmd = 0x0b,        \
  .frDmyClk = 1,              \
  .qpiFastReadCmd = 0x0b,     \
  .qpiFrDmyClk = 1,           \
  .fastReadDoCmd = 0x3b,      \
  .frDoDmyClk = 1,            \
  .fastReadDioCmd = 0xbb,     \
  .fastReadQoCmd = 0x6b,      \
  .frQoDmyClk = 1,            \
  .fastReadQioCmd = 0xeb,     \
  .qpiFastReadQioCmd = 0xeb,  \
  .qpiFrQioDmyClk = 2,        \
  .qpiPageProgramCmd = 0x02,  \
  .wrEnableIndex = 0,         \
  .busyIndex = 0,             \
  .wrEnableBit = 1,           \
  .busyBit = 0,               \
  .wrEnableWriteRegLen = 0,   \
  .wrEnableReadRegLen = 1,    \
  .qeReadRegLen = 1,          \
  .releasePowerDown = 0xab,   \
  .busyReadRegLen = 1,        \
  .enterQpi = 0x38,           \
  .exitQpi = 0xff,            \
  .cRExit = 0xff,             \
  .timePagePgm = 5

static const struct bl808_spi_flash_cfg_t flash_cfg_winb_80dv = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 0,
    .clkInvert = 0x3d,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0xef,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 2,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x01},
    .cReadMode = 0xff,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 20000,
    .pdDelay = 3,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_winb_16jv = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 1,
    .clkInvert = 0x3d,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0xef,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 1,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x31},
    .cReadMode = 0x20,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 20000,
    .pdDelay = 3,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t
    flash_cfg_winb_80ew_16fw_32jw_32fw_32fv = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0xef,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 1,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x31},
    .cReadMode = 0xa0,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 400,
    .timeE32k = 1600,
    .timeE64k = 2000,
    .timeCe = 20000,
    .pdDelay = 3,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_winb_128jw_128jv = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 0,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0xef,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 1,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x31},
    .cReadMode = 0xff,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 400,
    .timeE32k = 1600,
    .timeE64k = 2000,
    .timeCe = 33000,
    .pdDelay = 3,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_issi = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0x9d,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 0,
    .qeBit = 6,
    .qeWriteRegLen = 1,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x31},
    .cReadMode = 0xa0,
    .burstWrapCmd = 0xc0,
    .burstWrapCmdDmyClk = 0,
    .burstWrapDataMode = 0,
    .burstWrapData = 0x06,
    .deBurstWrapCmd = 0xc0,
    .deBurstWrapCmdDmyClk = 0,
    .deBurstWrapDataMode = 0,
    .deBurstWrapData = 0x00,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 20000,
    .pdDelay = 5,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_gd_md_40d = {
    COMMON_FLASH_CFG,
    .ioMode = 0x01,
    .cReadSupport = 0,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0x51,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 2,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x01},
    .cReadMode = 0xa0,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 20000,
    .pdDelay = 20,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t
    flash_cfg_gd_lq08c_le16c_lq32d_wq32e = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0xc8,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 2,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x01},
    .cReadMode = 0x20,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 20000,
    .pdDelay = 20,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_gd_q80e_q16e = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0xc8,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 2,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x01},
    .cReadMode = 0xa0,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 20000,
    .pdDelay = 20,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_gd_wq80e_wq16e = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0xc8,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 1,
    .frQioDmyClk = 4,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 2,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x01},
    .cReadMode = 0xa0,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 20000,
    .pdDelay = 20,
    .qeData = 18,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_gd_q32e_q128e = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0xc8,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 1,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x31},
    .cReadMode = 0x20,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 33000,
    .pdDelay = 20,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_mxic = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0xc2,
    .qpageProgramCmd = 0x38,
    .qppAddrMode = 2,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 0,
    .qeBit = 6,
    .qeWriteRegLen = 2,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x01},
    .cReadMode = 0xa5,
    .burstWrapCmd = 0xc0,
    .burstWrapCmdDmyClk = 0,
    .burstWrapDataMode = 0,
    .burstWrapData = 0x02,
    .deBurstWrapCmd = 0xc0,
    .deBurstWrapCmdDmyClk = 0,
    .deBurstWrapDataMode = 0,
    .deBurstWrapData = 0x10,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 20000,
    .pdDelay = 45,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_mxic_1635f = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0xc2,
    .qpageProgramCmd = 0x38,
    .qppAddrMode = 2,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 0,
    .qeBit = 6,
    .qeWriteRegLen = 1,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x01},
    .cReadMode = 0xa5,
    .burstWrapCmd = 0xc0,
    .burstWrapCmdDmyClk = 0,
    .burstWrapDataMode = 0,
    .burstWrapData = 0x02,
    .deBurstWrapCmd = 0xc0,
    .deBurstWrapCmdDmyClk = 0,
    .deBurstWrapDataMode = 0,
    .deBurstWrapData = 0x10,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 33000,
    .pdDelay = 45,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_mxic_25l256 = {
    COMMON_FLASH_CFG,
    .ioMode = 0x24,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0xc2,
    .qpageProgramCmd = 0x38,
    .qppAddrMode = 2,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 0,
    .qeBit = 6,
    .qeWriteRegLen = 2,
    .readRegCmd = {0x05, 0x15},
    .writeRegCmd = {0x01, 0x01},
    .cReadMode = 0xa5,
    .burstWrapCmd = 0xc0,
    .burstWrapCmdDmyClk = 0,
    .burstWrapDataMode = 0,
    .burstWrapData = 0x02,
    .deBurstWrapCmd = 0xc0,
    .deBurstWrapCmdDmyClk = 0,
    .deBurstWrapDataMode = 0,
    .deBurstWrapData = 0x10,
    .timeEsector = 400,
    .timeE32k = 1000,
    .timeE64k = 2000,
    .timeCe = 33000,
    .pdDelay = 20,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_xtx = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0x0b,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 2,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x01},
    .cReadMode = 0x20,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 6000,
    .timeE32k = 4000,
    .timeE64k = 4000,
    .timeCe = 65000,
    .pdDelay = 20,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_puya_q80l_q80h_q16h = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 1,
    .clkInvert = 0x3d,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0x85,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 2,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x01},
    .cReadMode = 0x20,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 450,
    .timeE32k = 1200,
    .timeE64k = 1800,
    .timeCe = 65000,
    .pdDelay = 8,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_puya_q32h = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0x85,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 1,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x31},
    .cReadMode = 0x20,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 20000,
    .pdDelay = 8,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_issi_25lp256 = {
    COMMON_FLASH_CFG,
    .ioMode = 0x24,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0x29,
    .mid = 0x9d,
    .qpageProgramCmd = 0x38,
    .qppAddrMode = 2,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x00,
    .qeIndex = 0,
    .qeBit = 6,
    .qeWriteRegLen = 1,
    .readRegCmd = {0x05},
    .writeRegCmd = {0x01},
    .cReadMode = 0xa0,
    .burstWrapCmd = 0xc0,
    .burstWrapCmdDmyClk = 0,
    .burstWrapDataMode = 0,
    .burstWrapData = 0x06,
    .deBurstWrapCmd = 0xc0,
    .deBurstWrapCmdDmyClk = 0,
    .deBurstWrapDataMode = 0,
    .deBurstWrapData = 0x00,
    .timeEsector = 300,
    .timeE32k = 500,
    .timeE64k = 1000,
    .timeCe = 65000,
    .pdDelay = 5,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_boya40 = {
    COMMON_FLASH_CFG,
    .ioMode = 0x01,
    .cReadSupport = 0,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0x68,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 2,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x01},
    .cReadMode = 0xa0,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 20000,
    .pdDelay = 20,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_boya = {
    COMMON_FLASH_CFG,
    .ioMode = 0x04,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0x68,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 1,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x31},
    .cReadMode = 0x20,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 33000,
    .pdDelay = 20,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_mx_kh25 = {
    COMMON_FLASH_CFG,
    .ioMode = 0x11,
    .cReadSupport = 0,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0xc2,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 1,
    .readRegCmd = {0x05},
    .writeRegCmd = {0x01},
    .cReadMode = 0x20,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 20000,
    .pdDelay = 20,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flash_cfg_winb_256fv = {
    COMMON_FLASH_CFG,
    .ioMode = 0x24,
    .cReadSupport = 1,
    .clkInvert = 0x3f,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0xef,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 1,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x31},
    .cReadMode = 0xa0,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 400,
    .timeE32k = 1600,
    .timeE64k = 2000,
    .timeCe = 33000,
    .pdDelay = 3,
    .qeData = 0,
};

static const struct bl808_spi_flash_cfg_t flashcfg_xtx_q80b_f16b = {
    COMMON_FLASH_CFG,
    .ioMode = 0x14,
    .cReadSupport = 1,
    .clkInvert = 0x01,
    .exit32BitsAddrCmd = 0xe9,
    .mid = 0x85,
    .qpageProgramCmd = 0x32,
    .qppAddrMode = 0,
    .frDioDmyClk = 0,
    .frQioDmyClk = 2,
    .writeVregEnableCmd = 0x50,
    .qeIndex = 1,
    .qeBit = 1,
    .qeWriteRegLen = 2,
    .readRegCmd = {0x05, 0x35},
    .writeRegCmd = {0x01, 0x01},
    .cReadMode = 0xa0,
    .burstWrapCmd = 0x77,
    .burstWrapCmdDmyClk = 3,
    .burstWrapDataMode = 2,
    .burstWrapData = 0x40,
    .deBurstWrapCmd = 0x77,
    .deBurstWrapCmdDmyClk = 3,
    .deBurstWrapDataMode = 2,
    .deBurstWrapData = 0xf0,
    .timeEsector = 300,
    .timeE32k = 1200,
    .timeE64k = 1200,
    .timeCe = 33000,
    .pdDelay = 20,
    .qeData = 0,
};

struct flash_info {
  uint8_t jedec_id[BL808_JEDEC_ID_SIZE];
  const struct bl808_spi_flash_cfg_t* cfg;
};

// SDK part labels are retained for cross-reference. IDs are in wire order.
static const struct flash_info flash_infos[] = {
    // gd_md04d_04_33
    {{0x51, 0x40, 0x13}, &flash_cfg_gd_md_40d},
    // mx_kh40_04_33
    {{0xc2, 0x20, 0x13}, &flash_cfg_mx_kh25},
    // xt_25f04d_04_33
    {{0x0b, 0x40, 0x13}, &flash_cfg_xtx},
    // boya_q04b_04_33
    {{0x68, 0x40, 0x13}, &flash_cfg_boya40},
    // zbit_04_33
    {{0x5e, 0x32, 0x13}, &flash_cfg_mx_kh25},
    // zbit_04_33
    {{0x5e, 0x60, 0x13}, &flash_cfg_winb_80ew_16fw_32jw_32fw_32fv},
    // winb_80dv_08_33
    {{0xef, 0x40, 0x14}, &flash_cfg_winb_80dv},
    // winb_80ew_08_18
    {{0xef, 0x60, 0x14}, &flash_cfg_winb_80ew_16fw_32jw_32fw_32fv},
    // gd_q08e_08_33
    {{0xc8, 0x40, 0x14}, &flash_cfg_gd_q80e_q16e},
    // gd_lq08c_08_18
    {{0xc8, 0x60, 0x14}, &flash_cfg_gd_lq08c_le16c_lq32d_wq32e},
    // gd_wq80e_80_33
    {{0xc8, 0x65, 0x14}, &flash_cfg_gd_wq80e_wq16e},
    // mx_kh80_08_33
    {{0xc2, 0x20, 0x14}, &flash_cfg_mx_kh25},
    // xt_25q80b_08_18
    {{0x0b, 0x60, 0x14}, &flashcfg_xtx_q80b_f16b},
    // boya_q08b_08_33
    {{0x68, 0x40, 0x14}, &flash_cfg_boya},
    // zbit_08_33
    {{0x5e, 0x32, 0x14}, &flash_cfg_mx_kh25},
    // zbit_08_33
    {{0x5e, 0x60, 0x14}, &flash_cfg_winb_80ew_16fw_32jw_32fw_32fv},
    // xm_qh80_08_33
    {{0x20, 0x40, 0x14}, &flash_cfg_winb_16jv},
    // fm25q80_80_33
    {{0xa1, 0x40, 0x14}, &flash_cfg_gd_q80e_q16e},
    // puya_q80l/h_08_18/33
    {{0x85, 0x60, 0x14}, &flash_cfg_puya_q80l_q80h_q16h},
    // issi_08_33
    {{0x9d, 0x60, 0x14}, &flash_cfg_issi},
    // issi_08_18
    {{0x9d, 0x70, 0x14}, &flash_cfg_issi},
    // th25q80_80_33
    {{0xcd, 0x60, 0x14}, &flash_cfg_gd_lq08c_le16c_lq32d_wq32e},
    // py25q80hb_80_33
    {{0x85, 0x20, 0x14}, &flash_cfg_puya_q80l_q80h_q16h},
    // winb_16dv_16_33
    {{0xef, 0x40, 0x15}, &flash_cfg_puya_q80l_q80h_q16h},
    // wb_16jv_16_33
    {{0xef, 0x70, 0x15}, &flash_cfg_winb_16jv},
    // winb_16fw_16_18
    {{0xef, 0x60, 0x15}, &flash_cfg_winb_80ew_16fw_32jw_32fw_32fv},
    // gd_q16e_16_33
    {{0xc8, 0x40, 0x15}, &flash_cfg_gd_q80e_q16e},
    // gd_le16c_16_18
    {{0xc8, 0x60, 0x15}, &flash_cfg_gd_lq08c_le16c_lq32d_wq32e},
    // gd_wq16e_16_33
    {{0xc8, 0x65, 0x15}, &flash_cfg_gd_wq80e_wq16e},
    // mx_kh16_16_33
    {{0xc2, 0x20, 0x15}, &flash_cfg_mx_kh25},
    // xt_25f16b_16_33
    {{0x0b, 0x40, 0x15}, &flashcfg_xtx_q80b_f16b},
    // xt_25w08f_08_1833
    {{0x0b, 0x65, 0x15}, &flash_cfg_winb_16jv},
    // boya_q16b_16_33
    {{0x68, 0x40, 0x15}, &flash_cfg_boya},
    // zb_wq16a_16_33
    {{0x5e, 0x34, 0x15}, &flash_cfg_gd_q32e_q128e},
    // zb_vq16_16_33
    {{0x5e, 0x60, 0x15}, &flash_cfg_gd_q32e_q128e},
    // zb_16b_16_33
    {{0x5e, 0x40, 0x15}, &flash_cfg_gd_q32e_q128e},
    // xm_qh16_16_33
    {{0x20, 0x40, 0x15}, &flash_cfg_winb_16jv},
    // fm25q16a_16_33
    {{0xa1, 0x40, 0x15}, &flash_cfg_winb_80ew_16fw_32jw_32fw_32fv},
    // puya_q16h_16_33
    {{0x85, 0x60, 0x15}, &flash_cfg_puya_q80l_q80h_q16h},
    // py25q16hb_16_33
    {{0x85, 0x20, 0x15}, &flash_cfg_puya_q80l_q80h_q16h},
    // issi_16_33
    {{0x9d, 0x60, 0x15}, &flash_cfg_issi},
    // issi_16_18
    {{0x9d, 0x70, 0x15}, &flash_cfg_issi},
    // th25q16_16_33
    {{0xeb, 0x60, 0x15}, &flash_cfg_gd_q80e_q16e},
    // zd25a16_16_33
    {{0xba, 0x60, 0x15}, &flashcfg_xtx_q80b_f16b},
    // gt25q16_16_33
    {{0xc4, 0x60, 0x15}, &flash_cfg_winb_16jv},
    // py25q32hb_32_33
    {{0x85, 0x20, 0x16}, &flash_cfg_puya_q80l_q80h_q16h},
    // winb_32fv_32_33
    {{0xef, 0x40, 0x16}, &flash_cfg_winb_80ew_16fw_32jw_32fw_32fv},
    // winb_32fw_32_18
    {{0xef, 0x60, 0x16}, &flash_cfg_winb_80ew_16fw_32jw_32fw_32fv},
    // winb_32jw_32_18
    {{0xef, 0x80, 0x16}, &flash_cfg_winb_80ew_16fw_32jw_32fw_32fv},
    // gd_q32c_32_33
    {{0xc8, 0x40, 0x16}, &flash_cfg_gd_q32e_q128e},
    // gd_lq32d_32_18
    {{0xc8, 0x60, 0x16}, &flash_cfg_gd_lq08c_le16c_lq32d_wq32e},
    // gd_wq32e_32_33
    {{0xc8, 0x65, 0x16}, &flash_cfg_gd_lq08c_le16c_lq32d_wq32e},
    // xt_25f32b_32_33
    {{0x0b, 0x40, 0x16}, &flash_cfg_xtx},
    // xt_25q32b_32_18
    {{0x0b, 0x60, 0x16}, &flash_cfg_xtx},
    // boya_q32b_32_33
    {{0x68, 0x40, 0x16}, &flash_cfg_boya},
    // zb_32b_32_33
    {{0x5e, 0x40, 0x16}, &flash_cfg_gd_q32e_q128e},
    // xm_qh32_32_33
    {{0x20, 0x40, 0x16}, &flash_cfg_winb_16jv},
    // xm_lu32_32_18
    {{0x20, 0x50, 0x16}, &flash_cfg_winb_16jv},
    // fm25q32_32_33
    {{0xa1, 0x40, 0x16}, &flash_cfg_gd_q80e_q16e},
    // puya_q32h_32_33
    {{0x85, 0x60, 0x16}, &flash_cfg_puya_q32h},
    // issi_32_33
    {{0x9d, 0x60, 0x16}, &flash_cfg_issi},
    // issi_32_18
    {{0x9d, 0x70, 0x16}, &flash_cfg_issi},
    // gt25q32_32_33
    {{0xc4, 0x60, 0x16}, &flash_cfg_winb_16jv},
    // sk25e032_32_33
    {{0x25, 0x61, 0x16}, &flash_cfg_puya_q80l_q80h_q16h},
    // gt25q80_08_33
    {{0xc4, 0x60, 0x14}, &flash_cfg_winb_16jv},
    // uc25wq80_08_33
    {{0xb3, 0x60, 0x14}, &flash_cfg_winb_16jv},
    // boya_q32a_32_18
    {{0x68, 0x60, 0x16}, &flash_cfg_boya},
    // xm_lu16_16_18
    {{0x20, 0x50, 0x15}, &flash_cfg_winb_16jv},
    // puya_q64h_64_33
    {{0x85, 0x60, 0x17}, &flash_cfg_puya_q32h},
    // wb_64jv_64_33
    {{0xef, 0x40, 0x17}, &flash_cfg_winb_128jw_128jv},
    // fm25q64_64_33
    {{0xa1, 0x40, 0x17}, &flash_cfg_winb_80ew_16fw_32jw_32fw_32fv},
    // py25q64ha_64_33
    {{0x85, 0x20, 0x17}, &flash_cfg_puya_q80l_q80h_q16h},
    // wb_64jw_64_18
    {{0xef, 0x60, 0x17}, &flash_cfg_winb_128jw_128jv},
    // gd_64e_64_33
    {{0xc8, 0x40, 0x17}, &flash_cfg_gd_q32e_q128e},
    // gd_lq64e_64_18
    {{0xc8, 0x60, 0x17}, &flash_cfg_gd_lq08c_le16c_lq32d_wq32e},
    // xt_f64b_64_33
    {{0x0b, 0x40, 0x17}, &flash_cfg_xtx},
    // boya_q64a_64_33
    {{0x68, 0x40, 0x17}, &flash_cfg_boya},
    // zb_vq64_64_33
    {{0x5e, 0x40, 0x17}, &flash_cfg_gd_q32e_q128e},
    // xm_qh64_64_33
    {{0x20, 0x40, 0x17}, &flash_cfg_winb_16jv},
    // xm_qw64_64_1833
    {{0x20, 0x42, 0x17}, &flash_cfg_winb_16jv},
    // gt25q64_64_33
    {{0xc4, 0x60, 0x17}, &flash_cfg_winb_16jv},
    // fm25q128_128_33
    {{0xa1, 0x40, 0x18}, &flash_cfg_winb_80ew_16fw_32jw_32fw_32fv},
    // py25q128ha_128_33
    {{0x85, 0x20, 0x18}, &flash_cfg_puya_q80l_q80h_q16h},
    // winb_128jv_128_33
    {{0xef, 0x40, 0x18}, &flash_cfg_winb_128jw_128jv},
    // winb_128jv_128_33
    {{0xef, 0x70, 0x18}, &flash_cfg_winb_128jw_128jv},
    // winb_128jw_128_18
    {{0xef, 0x60, 0x18}, &flash_cfg_winb_128jw_128jv},
    // winb_128jw_128_18
    {{0xef, 0x80, 0x18}, &flash_cfg_winb_128jw_128jv},
    // gd_q128e_128_33
    {{0xc8, 0x40, 0x18}, &flash_cfg_gd_q32e_q128e},
    // gd_lq128e_128_18
    {{0xc8, 0x60, 0x18}, &flash_cfg_gd_lq08c_le16c_lq32d_wq32e},
    // gd_wq128e_128_1833
    {{0xc8, 0x65, 0x18}, &flash_cfg_gd_q32e_q128e},
    // mx_25l128_128_33
    {{0xc2, 0x20, 0x18}, &flash_cfg_mxic_1635f},
    // xt_25f128b_128_33
    {{0x0b, 0x40, 0x18}, &flash_cfg_xtx},
    // boya_q128a_128_33
    {{0x68, 0x40, 0x18}, &flash_cfg_boya},
    // xm_qh128_128_33
    {{0x20, 0x40, 0x18}, &flash_cfg_gd_q32e_q128e},
    // zb_vq128_128_33
    {{0x5e, 0x40, 0x18}, &flash_cfg_gd_q32e_q128e},
    // fm25w_128_128_1833
    {{0xa1, 0x28, 0x18}, &flash_cfg_winb_16jv},
    // puya_q128h_128_33
    {{0x85, 0x60, 0x18}, &flash_cfg_puya_q32h},
    // wb_256fv_256_33
    {{0xef, 0x40, 0x19}, &flash_cfg_winb_256fv},
    // py25q256hb_256_33
    {{0x85, 0x20, 0x19}, &flash_cfg_puya_q80l_q80h_q16h},
    // mx_25l256_256_33
    {{0xc2, 0x20, 0x19}, &flash_cfg_mxic_25l256},
    // issi_25lp256_33
    {{0x9d, 0x60, 0x19}, &flash_cfg_issi_25lp256},
    // mx_25v80_08_18
    {{0xc2, 0x25, 0x34}, &flash_cfg_mxic},
    // mx_25u16_35_18
    {{0xc2, 0x25, 0x35}, &flash_cfg_mxic_1635f},
    // mx_25v32_32_18
    {{0xc2, 0x25, 0x36}, &flash_cfg_mxic},
    // mx_u25643g_256_18
    {{0xc2, 0x25, 0x39}, &flash_cfg_mxic_25l256},
    // gd_wq64e_64_1833
    {{0xc8, 0x65, 0x17}, &flash_cfg_gd_q32e_q128e},
};

const struct bl808_spi_flash_cfg_t* bl808_flash_table_find(
    const uint8_t jedec_id[BL808_JEDEC_ID_SIZE]) {
  for (size_t i = 0; i < sizeof(flash_infos) / sizeof(flash_infos[0]); i++) {
    if (memcmp(flash_infos[i].jedec_id, jedec_id, BL808_JEDEC_ID_SIZE) == 0) {
      return flash_infos[i].cfg;
    }
  }
  return NULL;
}
