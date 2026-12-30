// SPDX-License-Identifier: MIT
#include "error_codes.h"

static_assert(BLISP_EASY_ERR_CHECK_IMAGE_FAILED == -101,
              "Keep the easy API error value stable.");
static_assert(PARSED_ERROR_INVALID_FILETYPE == -0x1000 &&
                  PARSED_ERROR_CANT_OPEN_FILE == -0x1001 &&
                  PARSED_ERROR_BAD_DFU == -0x1002 &&
                  PARSED_ERROR_TOO_BIG == -0x1003 &&
                  PARSED_ERROR_OUT_OF_MEMORY == -0x1004 &&
                  PARSED_ERROR_BAD_DFU_SUFFIX_LENGTH == -0x1005,
              "Keep firmware parser error values stable.");
static_assert(HEX_PARSE_ERROR_INVALID_FORMAT == -0x2001 &&
                  HEX_PARSE_ERROR_CHECKSUM == -0x2002 &&
                  HEX_PARSE_ERROR_UNSUPPORTED_RECORD == -0x2003 &&
                  HEX_PARSE_ERROR_TOO_LARGE == -0x2004 &&
                  HEX_PARSE_ERROR_OUT_OF_MEMORY == -1,
              "Keep HEX parser error values stable.");
static_assert(FLASH_LAYOUT_OK == 0 && FLASH_LAYOUT_EMPTY == 1 &&
                  FLASH_LAYOUT_OUT_OF_RANGE == 2 &&
                  FLASH_LAYOUT_HEADER_WITHOUT_CODE == 3 &&
                  FLASH_LAYOUT_HEADER_MISPLACED == 4 &&
                  FLASH_LAYOUT_HEADER_INVALID == 5 &&
                  FLASH_LAYOUT_HEADER_MISSING == 6,
              "Keep flash-layout result values stable.");

#include "blisp_session.h"

constexpr blisp_return_t kTransportError = BLISP_EASY_ERR_TRANSPORT_ERROR;
static_assert(kTransportError == -100,
              "Keep the public transport error value stable.");

// Existing C++ callers may wrap legacy headers after including the session API.
extern "C" {
#include "blisp.h"
}

#include <gtest/gtest.h>
#include "blisp_bl808_flash.h"
#include "blisp_easy.h"
#include "blisp_struct.h"
#include "blisp_util.h"

TEST(PublicHeaders, LegacyApisLinkAfterSessionHeader) {
  struct blisp_device device = {};
  ASSERT_EQ(blisp_device_init(&device, &blisp_chip_bl70x), BLISP_OK);
  EXPECT_EQ(device.chip, &blisp_chip_bl70x);
  EXPECT_EQ(blisp_firmware_get_dfu_suffix(nullptr), nullptr);

  uint8_t data[] = {0x12, 0x34};
  struct blisp_easy_transport transport =
      blisp_easy_transport_new_from_memory(data, sizeof(data));
  EXPECT_EQ(transport.data.memory.data_location, data);
  EXPECT_EQ(blisp_easy_flash_read_callback(&device, 0, sizeof(data), nullptr,
                                           nullptr, nullptr),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(crc32_calculate(nullptr, 0), 0u);

  const struct bl808_flash_info info = {};
  const struct bl808_spi_flash_cfg_t config = {};
  EXPECT_EQ(bl808_flash_configure(&device, &info, &config, false),
            BLISP_ERR_FLASH_CONFIG);
}
