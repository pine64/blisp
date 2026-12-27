// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <cstddef>
#include <cstring>
#include <map>
#include <string>
#include "fake_serial_port.h"

extern "C" {
#include "blisp_bl808_flash.h"
#include "blisp_struct.h"
#include "chip/bl808_flash_table.h"
}

static constexpr uint8_t kExternalPins = 0x04;
static constexpr uint16_t kChipError = 0x0001;
static constexpr size_t kInterfaceSize = 4;

static const Bytes kWinbondId = {0xef, 0x60, 0x18, 0x80};
static const Bytes kUnknownId = {0x12, 0x34, 0x17, 0x80};
static const Bytes kBlankId = {0xff, 0xff, 0xff, 0x80};

// BL808 SDK flash_cfg_winb_128jw_128jv, compiled from
// drivers/lhal/src/flash/bflb_sf_cfg.c.
static const Bytes kWinbondConfig = {
    0x04, 0x00, 0x01, 0x3f, 0x66, 0x99, 0xff, 0x03, 0x9f, 0x00, 0xb7, 0xe9,
    0x04, 0xef, 0x00, 0x01, 0xc7, 0x20, 0x52, 0xd8, 0x06, 0x02, 0x32, 0x00,
    0x0b, 0x01, 0x0b, 0x01, 0x3b, 0x01, 0xbb, 0x00, 0x6b, 0x01, 0xeb, 0x02,
    0xeb, 0x02, 0x02, 0x50, 0x00, 0x01, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01,
    0x01, 0x01, 0xab, 0x01, 0x05, 0x35, 0x00, 0x00, 0x01, 0x31, 0x00, 0x00,
    0x38, 0xff, 0xff, 0xff, 0x77, 0x03, 0x02, 0x40, 0x77, 0x03, 0x02, 0xf0,
    0x90, 0x01, 0x40, 0x06, 0xd0, 0x07, 0x05, 0x00, 0xe8, 0x80, 0x03, 0x00};

// SDK flash_cfg_mxic_25l256, compiled for BL808.
static const Bytes kMacronixConfig = {
    0x24, 0x01, 0x01, 0x3f, 0x66, 0x99, 0xff, 0x03, 0x9f, 0x00, 0xb7, 0xe9,
    0x04, 0xc2, 0x00, 0x01, 0xc7, 0x20, 0x52, 0xd8, 0x06, 0x02, 0x38, 0x02,
    0x0b, 0x01, 0x0b, 0x01, 0x3b, 0x01, 0xbb, 0x00, 0x6b, 0x01, 0xeb, 0x02,
    0xeb, 0x02, 0x02, 0x50, 0x00, 0x00, 0x00, 0x01, 0x06, 0x00, 0x00, 0x01,
    0x02, 0x01, 0xab, 0x01, 0x05, 0x15, 0x00, 0x00, 0x01, 0x01, 0x00, 0x00,
    0x38, 0xff, 0xa5, 0xff, 0xc0, 0x00, 0x00, 0x02, 0xc0, 0x00, 0x00, 0x10,
    0x90, 0x01, 0xe8, 0x03, 0xd0, 0x07, 0x05, 0x00, 0xe8, 0x80, 0x14, 0x00};

// Fallback parameters from a Bouffalo programming trace.
static const Bytes kDefaultConfig = {
    0x04, 0x01, 0x00, 0x00, 0x66, 0x99, 0xff, 0x03, 0x9f, 0x00, 0xb7, 0xe9,
    0x04, 0xef, 0x00, 0x01, 0xc7, 0x20, 0x52, 0xd8, 0x06, 0x02, 0x32, 0x00,
    0x0b, 0x01, 0x0b, 0x01, 0x3b, 0x01, 0xbb, 0x00, 0x6b, 0x01, 0xeb, 0x02,
    0xeb, 0x02, 0x02, 0x50, 0x00, 0x01, 0x00, 0x01, 0x01, 0x00, 0x02, 0x01,
    0x01, 0x01, 0xab, 0x01, 0x05, 0x35, 0x00, 0x00, 0x01, 0x31, 0x00, 0x00,
    0x38, 0xff, 0xa0, 0xff, 0x77, 0x03, 0x02, 0x40, 0x77, 0x03, 0x02, 0xf0,
    0x2c, 0x01, 0xb0, 0x04, 0xb0, 0x04, 0x05, 0x00, 0xe8, 0x80, 0x03, 0x00};

// Set neighbouring eFuse bits to catch an incorrect sf_pin_cfg mask.
static uint32_t sw_usage_0(uint8_t pin_cfg) {
  return 0xFFF83FFFu | static_cast<uint32_t>(pin_cfg) << 14;
}

static Bytes concat(Bytes first, const Bytes& second) {
  first.insert(first.end(), second.begin(), second.end());
  return first;
}

static bool contains(const std::string& text, const std::string& part) {
  return text.find(part) != std::string::npos;
}

class Bl808Flash : public ::testing::Test {
 protected:
  FakeSerialPort port;
  struct blisp_device device = open_fake_device(port, blisp_chip_bl808);
  std::map<uint8_t, Bytes> flashes;
  uint8_t selected_pins = 0xFF;
  struct bl808_flash_info info = {};

  void SetUp() override {
    port.on_command = [this](const SentCommand& command) -> Bytes {
      if (command.id == BLISP_CMD_FLASH_SET_PARA) {
        selected_pins = command.payload.at(0);
        return ok_response();
      }
      auto flash = flashes.find(selected_pins);
      return ok_response(flash == flashes.end() ? kBlankId : flash->second);
    };
  }

  Bytes tried_pins() const {
    Bytes pins;
    for (const SentCommand& command : port.commands) {
      if (command.id == BLISP_CMD_FLASH_SET_PARA) {
        pins.push_back(command.payload.at(0));
      }
    }
    return pins;
  }

  uint32_t detect_capacity(uint8_t capacity_code) {
    flashes[kExternalPins] = {0xef, 0x40, capacity_code, 0x80};
    EXPECT_EQ(bl808_flash_detect(&device, sw_usage_0(kExternalPins), &info),
              BLISP_OK);
    return info.capacity;
  }

  std::string configure(const Bytes& jedec_id,
                        const struct bl808_spi_flash_cfg_t* user_cfg,
                        bool allow_default = false) {
    info.pin_cfg = kExternalPins;
    memcpy(info.jedec_id, jedec_id.data(), sizeof(info.jedec_id));
    ::testing::internal::CaptureStderr();
    EXPECT_EQ(bl808_flash_configure(&device, &info, user_cfg, allow_default),
              BLISP_OK);
    return ::testing::internal::GetCapturedStderr();
  }

  void expect_configured(const Bytes& config) {
    ASSERT_FALSE(port.commands.empty());
    EXPECT_EQ(port.commands.back().id, BLISP_CMD_FLASH_SET_PARA);
    EXPECT_EQ(port.commands.back().payload,
              concat({kExternalPins, 0x41, 0x01, 0x00}, config));
  }
};

TEST_F(Bl808Flash, SendsVendorSequence) {
  flashes[kExternalPins] = kWinbondId;
  ASSERT_EQ(bl808_flash_detect(&device, sw_usage_0(kExternalPins), &info),
            BLISP_OK);
  EXPECT_EQ(info.pin_cfg, kExternalPins);
  EXPECT_EQ(Bytes(info.jedec_id, info.jedec_id + 3), Bytes({0xef, 0x60, 0x18}));
  EXPECT_EQ(info.capacity, 16u * 1024 * 1024);
  ASSERT_EQ(bl808_flash_configure(&device, &info, nullptr, false), BLISP_OK);

  ASSERT_EQ(port.commands.size(), 3u);
  EXPECT_EQ(port.commands[0].id, 0x3B);
  EXPECT_EQ(port.commands[0].payload, Bytes({0x04, 0x41, 0x01, 0x00}));
  // Sum of the length and payload bytes
  EXPECT_EQ(port.commands[0].checksum, 0x04 + 0x04 + 0x41 + 0x01);
  EXPECT_EQ(port.commands[1].id, 0x36);
  EXPECT_TRUE(port.commands[1].payload.empty());
  EXPECT_EQ(port.commands[2].id, 0x3B);
  expect_configured(kWinbondConfig);
}

TEST_F(Bl808Flash, UsesPinsFromEfuse) {
  for (uint8_t pins : {0x00, 0x01, 0x02, 0x03, 0x04, 0x14, 0x15, 0x16, 0x17}) {
    SCOPED_TRACE(static_cast<int>(pins));
    port.commands.clear();
    flashes = {{pins, kWinbondId}};
    ASSERT_EQ(bl808_flash_detect(&device, sw_usage_0(pins), &info), BLISP_OK);
    EXPECT_EQ(info.pin_cfg, pins);
    EXPECT_EQ(tried_pins(), Bytes({pins}));
  }
}

TEST_F(Bl808Flash, TriesOtherPinsWhenFirstAreBlank) {
  flashes[0x17] = kWinbondId;
  ASSERT_EQ(bl808_flash_detect(&device, sw_usage_0(0x02), &info), BLISP_OK);
  EXPECT_EQ(info.pin_cfg, 0x17);
  EXPECT_EQ(tried_pins(),
            Bytes({0x02, 0x04, 0x00, 0x01, 0x03, 0x14, 0x15, 0x16, 0x17}));
}

TEST_F(Bl808Flash, SkipsInvalidPinsFromEfuse) {
  flashes[kExternalPins] = kWinbondId;
  for (uint8_t pins : {0x05, 0x08, 0x13, 0x18, 0x1F}) {
    SCOPED_TRACE(static_cast<int>(pins));
    port.commands.clear();
    ASSERT_EQ(bl808_flash_detect(&device, sw_usage_0(pins), &info), BLISP_OK);
    EXPECT_EQ(tried_pins(), Bytes({kExternalPins}));
  }
}

TEST_F(Bl808Flash, TreatsHalfBlankIdsAsNoFlash) {
  for (const Bytes& id :
       {Bytes({0x00, 0x00, 0x18, 0x80}), Bytes({0xef, 0x00, 0x00, 0x80}),
        Bytes({0xff, 0xff, 0x18, 0x80}), Bytes({0xef, 0xff, 0xff, 0x80}),
        Bytes({0x00, 0x00, 0x00, 0x00})}) {
    flashes = {{kExternalPins, id}, {0x00, kWinbondId}};
    ASSERT_EQ(bl808_flash_detect(&device, sw_usage_0(kExternalPins), &info),
              BLISP_OK);
    EXPECT_EQ(info.pin_cfg, 0x00);
  }
}

TEST_F(Bl808Flash, FailsWithoutFlash) {
  info.pin_cfg = 0xAA;
  ::testing::internal::CaptureStderr();
  blisp_return_t ret =
      bl808_flash_detect(&device, sw_usage_0(kExternalPins), &info);
  std::string error = ::testing::internal::GetCapturedStderr();
  EXPECT_EQ(ret, BLISP_ERR_DEVICE_NOT_FOUND);
  EXPECT_TRUE(contains(error, "No flash answered")) << error;
  EXPECT_EQ(tried_pins(),
            Bytes({0x04, 0x00, 0x01, 0x02, 0x03, 0x14, 0x15, 0x16, 0x17}));
  EXPECT_EQ(info.pin_cfg, 0xAA);
}

TEST_F(Bl808Flash, DecodesCapacity) {
  EXPECT_EQ(detect_capacity(0x14), 1024u * 1024);
  EXPECT_EQ(detect_capacity(0x19), 32u * 1024 * 1024);
  EXPECT_EQ(detect_capacity(0x1F), 1u << 31);
  // Macronix MX25U25643G, 256 Mbit
  EXPECT_EQ(detect_capacity(0x39), 32u * 1024 * 1024);
}

TEST_F(Bl808Flash, ReportsUnknownCapacity) {
  for (uint8_t code : {0x01, 0x0F, 0x20, 0x40, 0x58, 0x98, 0xFE}) {
    EXPECT_EQ(detect_capacity(code), 0u) << static_cast<int>(code);
  }
}

TEST_F(Bl808Flash, KnownFlashGetsItsConfigWithoutWarning) {
  EXPECT_EQ(configure(kWinbondId, nullptr), "");
  expect_configured(kWinbondConfig);
  EXPECT_EQ(configure({0xc2, 0x20, 0x19}, nullptr), "");
  expect_configured(kMacronixConfig);
}

TEST_F(Bl808Flash, UnknownFlashGetsDefaultConfigAndWarning) {
  std::string error = configure(kUnknownId, nullptr, true);
  EXPECT_TRUE(contains(error, "Warning")) << error;
  EXPECT_TRUE(contains(error, "123417")) << error;
  expect_configured(kDefaultConfig);
}

TEST_F(Bl808Flash, SendsUserConfigAsItIs) {
  struct bl808_spi_flash_cfg_t user_cfg;
  Bytes bytes;
  for (size_t i = 0; i < sizeof(user_cfg); i++) {
    bytes.push_back(static_cast<uint8_t>(i + 1));
  }
  memcpy(&user_cfg, bytes.data(), sizeof(user_cfg));
  user_cfg.mid = 0xef;
  bytes[offsetof(struct bl808_spi_flash_cfg_t, mid)] = 0xef;

  EXPECT_EQ(configure(kWinbondId, &user_cfg), "");
  expect_configured(bytes);
  EXPECT_EQ(device.sector_size_bytes, user_cfg.sectorSize * 1024u);
  EXPECT_EQ(device.page_size_bytes, user_cfg.pageSize);
}

TEST_F(Bl808Flash, WarnsWhenUserConfigIsForOtherManufacturer) {
  struct bl808_spi_flash_cfg_t user_cfg = {};
  user_cfg.mid = 0xc8;
  user_cfg.pageSize = 256;
  user_cfg.sectorSize = 4;
  std::string error = configure(kWinbondId, &user_cfg);
  EXPECT_TRUE(contains(error, "Warning")) << error;
  EXPECT_TRUE(contains(error, "0xC8")) << error;
  EXPECT_TRUE(contains(error, "ef6018")) << error;
  EXPECT_EQ(port.commands.back().payload.at(
                kInterfaceSize + offsetof(struct bl808_spi_flash_cfg_t, mid)),
            0xc8);
}

TEST_F(Bl808Flash, StopsOnChipErrors) {
  const uint32_t usage = sw_usage_0(kExternalPins);
  port.on_command = [](const SentCommand&) {
    return fail_response(kChipError);
  };
  EXPECT_EQ(bl808_flash_detect(&device, usage, &info), BLISP_ERR_CHIP_ERR);
  EXPECT_EQ(device.error_code, kChipError);
  EXPECT_EQ(port.commands.size(), 1u);
  EXPECT_EQ(bl808_flash_configure(&device, &info, nullptr, true),
            BLISP_ERR_CHIP_ERR);

  port.commands.clear();
  port.on_command = [](const SentCommand& command) {
    return command.id == BLISP_CMD_FLASH_READ_JEDECID
               ? fail_response(kChipError)
               : ok_response();
  };
  EXPECT_EQ(bl808_flash_detect(&device, usage, &info), BLISP_ERR_CHIP_ERR);
  EXPECT_EQ(port.commands.size(), 2u);
}

TEST_F(Bl808Flash, StopsWithoutResponse) {
  port.on_command = nullptr;
  EXPECT_EQ(bl808_flash_detect(&device, sw_usage_0(kExternalPins), &info),
            BLISP_ERR_NO_RESPONSE);
  EXPECT_EQ(port.commands.size(), 1u);
}

TEST_F(Bl808Flash, RejectsJedecIdOfWrongLength) {
  for (const Bytes& id : {Bytes({}), Bytes({0xef, 0x60, 0x18}),
                          Bytes({0xef, 0x60, 0x18, 0x80, 0x00})}) {
    flashes = {{kExternalPins, id}};
    EXPECT_EQ(bl808_flash_detect(&device, sw_usage_0(kExternalPins), &info),
              BLISP_ERR_INVALID_RESPONSE);
  }
}

TEST_F(Bl808Flash, RejectsZeroGeometryBeforeSendingConfig) {
  struct bl808_spi_flash_cfg_t config = {};
  config.mid = info.jedec_id[0] = 0xef;
  EXPECT_EQ(bl808_flash_configure(&device, &info, &config, false),
            BLISP_ERR_FLASH_CONFIG);
  EXPECT_TRUE(port.commands.empty());
}

TEST_F(Bl808Flash, EraseDeadlinesUseConfiguredGeometryAndTimings) {
  struct bl808_spi_flash_cfg_t cfg = {};
  cfg.mid = kWinbondId[0];
  cfg.sectorSize = 8;
  cfg.pageSize = 256;
  cfg.timeEsector = 6000;
  cfg.timeCe = 0x8000 | 300;  // Seconds, SDK bflb_sflash.c
  EXPECT_EQ(configure(kWinbondId, &cfg), "");
  port.on_command = [](const SentCommand&) { return ok_response(); };
  ASSERT_EQ(blisp_device_flash_erase(&device, 0, 8191), BLISP_OK);
  auto one_sector_ms = port.read_timeouts_ms.back();
  EXPECT_GT(one_sector_ms, 6000u);
  ASSERT_EQ(blisp_device_flash_erase(&device, 0, 8192), BLISP_OK);
  EXPECT_GT(port.read_timeouts_ms.back(), one_sector_ms);
  ASSERT_EQ(blisp_device_chip_erase(&device), BLISP_OK);
  EXPECT_GT(port.read_timeouts_ms.back(), 300000u);
}
