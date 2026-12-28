// SPDX-License-Identifier: MIT
#include "error_codes.h"

static_assert(BLISP_EASY_ERR_CHECK_IMAGE_FAILED == -101,
              "Keep the easy API error value stable.");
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
