// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <algorithm>
#include <cstring>
#include <set>
#include <string>
#include <vector>
#include "bl808_boot_header.h"
extern "C" {
#include "blisp_util.h"
#include "flash_layout.h"
}

static constexpr size_t kBl808CodeOffset = 0x1000;

static std::vector<uint8_t> image_from_header(const bl808_bootheader_t& header,
                                              size_t length) {
  std::vector<uint8_t> image(sizeof(header));
  std::memcpy(image.data(), &header, sizeof(header));
  image.resize(length, 0x5A);
  return image;
}

static std::vector<uint8_t> image_with_header(
    size_t length,
    uint32_t code_offset = kBl808CodeOffset) {
  bl808_bootheader_t header;
  std::memcpy(&header, kBl808Header, sizeof(header));
  header.basic_cfg.group_image_offset = code_offset;
  header.basic_cfg.img_len_cnt =
      length > code_offset ? static_cast<uint32_t>(length - code_offset) : 1;
  fill_crcs(&header);
  return image_from_header(header, length);
}

class FlashLayout : public ::testing::Test {
 protected:
  flash_layout_result_t plan(const struct blisp_chip& chip,
                             std::vector<uint8_t> data,
                             size_t file_address) {
    parsed_firmware_file_t image = {};
    image.payload = data.data();
    image.payload_length = data.size();
    image.file_address = file_address;
    image.payload_address = file_address >= chip.flash_map_address
                                ? file_address - chip.flash_map_address
                                : file_address;
    return plan_flash_layout(&chip, &image, &layout);
  }

  void expect_payload(uint32_t address, uint32_t length) {
    EXPECT_EQ(layout.payload.address, address);
    EXPECT_EQ(layout.payload.length, length);
  }

  void expect_header(boot_header_type_t type, uint32_t length) {
    EXPECT_EQ(layout.generated_header, type);
    EXPECT_EQ(layout.header.address, 0u);
    EXPECT_EQ(layout.header.length, length);
  }

  flash_layout_t layout = {};
};

// BL60x and BL70x

class FlashLayoutBl60xBl70x
    : public FlashLayout,
      public ::testing::WithParamInterface<const struct blisp_chip*> {};

INSTANTIATE_TEST_SUITE_P(Chips,
                         FlashLayoutBl60xBl70x,
                         ::testing::Values(&blisp_chip_bl60x,
                                           &blisp_chip_bl70x),
                         [](const auto& test) {
                           return std::string(test.param->type_str);
                         });

TEST_P(FlashLayoutBl60xBl70x, ImageAtZeroGetsHeader) {
  ASSERT_EQ(plan(*GetParam(), std::vector<uint8_t>(0x1000), 0),
            FLASH_LAYOUT_OK);
  expect_header(BOOT_HEADER_BL60X_BL70X, 176);
  expect_payload(0x2000, 0x1000);
}

TEST_P(FlashLayoutBl60xBl70x, ImageAtFlashMapGetsHeader) {
  ASSERT_EQ(plan(*GetParam(), {1}, 0x23000000), FLASH_LAYOUT_OK);
  expect_header(BOOT_HEADER_BL60X_BL70X, 176);
  expect_payload(0x2000, 1);
}

TEST_P(FlashLayoutBl60xBl70x, OtherAddressesAreWrittenInPlace) {
  ASSERT_EQ(plan(*GetParam(), std::vector<uint8_t>(0x70), 0x230FFC00),
            FLASH_LAYOUT_OK);
  EXPECT_EQ(layout.generated_header, BOOT_HEADER_NONE);
  expect_payload(0xFFC00, 0x70);

  ASSERT_EQ(plan(*GetParam(), {1, 2}, 1), FLASH_LAYOUT_OK);
  EXPECT_EQ(layout.generated_header, BOOT_HEADER_NONE);
  expect_payload(1, 2);
}

TEST_P(FlashLayoutBl60xBl70x, KeepsExistingBootHeader) {
  // Pinecil V2 flash dump: BFNP, FCFG and flashoffset 0x2000 at byte 128.
  std::vector<uint8_t> image(0x3000);
  std::memcpy(image.data(), "BFNP", 4);
  std::memcpy(image.data() + 8, "FCFG", 4);
  image[129] = 0x20;
  ASSERT_EQ(plan(*GetParam(), image, 0), FLASH_LAYOUT_OK);
  EXPECT_EQ(layout.generated_header, BOOT_HEADER_NONE);
  expect_payload(0, 0x3000);
  EXPECT_NE(plan(*GetParam(), image_with_header(0x3000), 0), FLASH_LAYOUT_OK);
  EXPECT_EQ(plan(blisp_chip_bl808, image, 0), FLASH_LAYOUT_HEADER_INVALID);

  std::memcpy(image.data() + 100, "PCFG", 4);
  ASSERT_EQ(plan(*GetParam(), image, 0), FLASH_LAYOUT_OK);
  // Legacy hash bytes can look like a BL808 group offset and segment count.
  image[0x85] = 0x10;
  image[0x8C] = 1;
  EXPECT_EQ(plan(blisp_chip_bl808, image, 0), FLASH_LAYOUT_HEADER_INVALID);
  image[100] = 'X';
  EXPECT_EQ(plan(*GetParam(), image, 0), FLASH_LAYOUT_HEADER_INVALID);
}

TEST_P(FlashLayoutBl60xBl70x, RejectsBl808EvenWithPlausibleLegacyOffset) {
  auto image = image_with_header(0x3000);
  // BL808 basic flags occupy the legacy flashoffset field.
  std::fill_n(image.begin() + 128, 4, 0);
  image[129] = 0x20;
  EXPECT_EQ(plan(*GetParam(), image, 0), FLASH_LAYOUT_HEADER_INVALID);
}

TEST_F(FlashLayout, RejectsInvalidHeaderFields) {
  for (size_t offset : {0u, 8u, 100u, 124u, 133u}) {
    auto image = image_with_header(0x3000);
    image[offset] = 0;
    EXPECT_EQ(plan(blisp_chip_bl808, image, 0), FLASH_LAYOUT_HEADER_INVALID);
  }
}

TEST_F(FlashLayout, RejectsDamagedBootAndFlashTags) {
  auto image = image_with_header(0x3000);
  image[0] = image[8] = 0;
  for (const auto* chip :
       {&blisp_chip_bl60x, &blisp_chip_bl70x, &blisp_chip_bl808}) {
    EXPECT_EQ(plan(*chip, image, 0), FLASH_LAYOUT_HEADER_INVALID);
  }
}

// Shared layout checks

TEST_F(FlashLayout, RejectsEmptyImage) {
  for (const auto* chip :
       {&blisp_chip_bl60x, &blisp_chip_bl70x, &blisp_chip_bl808}) {
    EXPECT_EQ(plan(*chip, {}, 0), FLASH_LAYOUT_EMPTY);
    EXPECT_EQ(plan(*chip, {}, chip->flash_map_address), FLASH_LAYOUT_EMPTY);
  }
}

TEST_F(FlashLayout, RejectsImagePastAddressRange) {
  struct blisp_chip chip = blisp_chip_bl60x;
  chip.flash_map_address = UINT32_MAX;
  ASSERT_EQ(plan(chip, {1, 2}, UINT32_MAX - 1), FLASH_LAYOUT_OK);
  expect_payload(UINT32_MAX - 1, 2);
  EXPECT_EQ(plan(chip, {1, 2, 3}, UINT32_MAX - 1), FLASH_LAYOUT_OUT_OF_RANGE);
}

TEST_F(FlashLayout, EveryResultHasItsOwnDescription) {
  std::set<std::string> descriptions;
  for (int i = FLASH_LAYOUT_OK; i <= FLASH_LAYOUT_HEADER_MISSING; i++) {
    descriptions.insert(
        describe_flash_layout_result(static_cast<flash_layout_result_t>(i)));
  }
  EXPECT_EQ(descriptions.size(), FLASH_LAYOUT_HEADER_MISSING + 1u);
}

// BL808 images with a boot header

TEST_F(FlashLayout, Bl808BinWithHeaderIsWrittenAtZero) {
  // Size of the BL808 whole_flash_data.bin fixture generated by Flash Cube.
  ASSERT_EQ(plan(blisp_chip_bl808, image_with_header(68480), 0),
            FLASH_LAYOUT_OK);
  EXPECT_EQ(layout.generated_header, BOOT_HEADER_NONE);
  expect_payload(0, 68480);
}

TEST_F(FlashLayout, Bl808HexWithHeaderSectionIsWrittenAtZero) {
  ASSERT_EQ(plan(blisp_chip_bl808, image_with_header(0x2000), 0x57FFF000),
            FLASH_LAYOUT_OK);
  EXPECT_EQ(layout.generated_header, BOOT_HEADER_NONE);
  expect_payload(0, 0x2000);
}

TEST_F(FlashLayout, Bl808Boot2HexIsWrittenAtZero) {
  // examples/boot2_isp/port/bl808/bflb_sp_boot2_iap_flash.ld in Bouffalo SDK
  ASSERT_EQ(
      plan(blisp_chip_bl808, image_with_header(0x3000, 0x2000), 0x57FFE000),
      FLASH_LAYOUT_OK);
  EXPECT_EQ(layout.generated_header, BOOT_HEADER_NONE);
  expect_payload(0, 0x3000);
}

TEST_F(FlashLayout, Bl808LpCoreHexIsWrittenWhereM0StartsIt) {
  // bsp/board/bl808dk/bl808_flash_lp.ld in Bouffalo SDK
  ASSERT_EQ(plan(blisp_chip_bl808, image_with_header(0x2000), 0x5801F000),
            FLASH_LAYOUT_OK);
  EXPECT_EQ(layout.generated_header, BOOT_HEADER_NONE);
  expect_payload(0x20000, 0x2000);
}

TEST_F(FlashLayout, Bl808HeaderNeedsCode) {
  // Truncate at the magic, header and code boundaries.
  for (size_t length :
       {size_t{4}, kBl808HeaderSize - 1, kBl808HeaderSize, kBl808CodeOffset}) {
    EXPECT_EQ(plan(blisp_chip_bl808, image_with_header(length), 0),
              FLASH_LAYOUT_HEADER_WITHOUT_CODE)
        << length;
  }
  ASSERT_EQ(plan(blisp_chip_bl808, image_with_header(kBl808CodeOffset + 1), 0),
            FLASH_LAYOUT_OK);
  expect_payload(0, 0x1001);
}

TEST_F(FlashLayout, Bl808RequiresDeclaredCodeEvenWithHashIgnored) {
  constexpr size_t length = kBl808CodeOffset + kBl808HeaderCodeLength;
  std::vector<uint8_t> image(kBl808Header, kBl808Header + kBl808HeaderSize);
  image.resize(length, 0x5A);
  ASSERT_EQ(plan(blisp_chip_bl808, image, 0), FLASH_LAYOUT_OK);
  expect_payload(0, length);
  image.pop_back();
  EXPECT_EQ(plan(blisp_chip_bl808, image, 0), FLASH_LAYOUT_HEADER_WITHOUT_CODE);
}

TEST_F(FlashLayout, Bl808ChecksProcessedLengthWithoutOverflow) {
  auto header = bl808_header;
  header.basic_cfg.hash_ignore = 0;
  header.basic_cfg.img_len_cnt = UINT32_MAX;
  fill_crcs(&header);
  EXPECT_EQ(plan(blisp_chip_bl808, image_from_header(header, 0x2000), 0),
            FLASH_LAYOUT_HEADER_WITHOUT_CODE);
  header.basic_cfg.img_len_cnt = 0;
  fill_crcs(&header);
  EXPECT_EQ(plan(blisp_chip_bl808, image_from_header(header, 0x2000), 0),
            FLASH_LAYOUT_HEADER_INVALID);
}

TEST_F(FlashLayout, Bl808AcceptsOnlyUnprocessedSdkPlaceholder) {
  // bsp/board/bl808dk/fw_header.c before the SDK image creation step.
  auto header = bl808_header;
  ASSERT_EQ(header.basic_cfg.img_len_cnt, 0x10000u);
  ASSERT_EQ(plan(blisp_chip_bl808, image_from_header(header, 0x2000), 0),
            FLASH_LAYOUT_OK);
  expect_payload(0, 0x2000);
  header.basic_cfg.hash_ignore = 0;
  EXPECT_EQ(plan(blisp_chip_bl808, image_from_header(header, 0x2000), 0),
            FLASH_LAYOUT_HEADER_WITHOUT_CODE);
  header = bl808_header;
  header.basic_cfg.hash[0] = 1;
  EXPECT_EQ(plan(blisp_chip_bl808, image_from_header(header, 0x2000), 0),
            FLASH_LAYOUT_HEADER_WITHOUT_CODE);
  header = bl808_header;
  fill_crcs(&header);
  EXPECT_EQ(plan(blisp_chip_bl808, image_from_header(header, 0x2000), 0),
            FLASH_LAYOUT_HEADER_WITHOUT_CODE);
}

TEST_F(FlashLayout, Bl808SegmentCountIsNotAByteLength) {
  auto header = bl808_header;
  header.basic_cfg.no_segment = 0;
  header.basic_cfg.hash_ignore = 0;
  header.basic_cfg.img_len_cnt = 2;
  fill_crcs(&header);
  ASSERT_EQ(plan(blisp_chip_bl808, image_from_header(header, 0x1001), 0),
            FLASH_LAYOUT_OK);
  expect_payload(0, 0x1001);
  EXPECT_EQ(plan(blisp_chip_bl808, image_from_header(header, 0x1000), 0),
            FLASH_LAYOUT_HEADER_WITHOUT_CODE);
  header.basic_cfg.img_len_cnt = 0;
  fill_crcs(&header);
  EXPECT_EQ(plan(blisp_chip_bl808, image_from_header(header, 0x2000), 0),
            FLASH_LAYOUT_HEADER_INVALID);
}

TEST_F(FlashLayout, Bl808RejectsMisplacedHeader) {
  for (size_t address : {0x1000u, 0x57000000u, 0x57FFEFFFu, 0x57FFF001u,
                         0x58000000u, 0x580FF000u}) {
    EXPECT_EQ(plan(blisp_chip_bl808, image_with_header(0x2000), address),
              FLASH_LAYOUT_HEADER_MISPLACED)
        << std::hex << address;
  }
}

// BL808 images without a boot header

TEST_F(FlashLayout, Bl808CodeGetsHeader) {
  // Raw binary, flash offset and linked XIP address.
  for (size_t address : {0x0u, 0x1000u, 0x58000000u}) {
    ASSERT_EQ(plan(blisp_chip_bl808, std::vector<uint8_t>(5000), address),
              FLASH_LAYOUT_OK)
        << std::hex << address;
    expect_header(BOOT_HEADER_BL808, 352);
    expect_payload(0x1000, 5000);
  }
}

TEST_F(FlashLayout, Bl808CodeShorterThanMagicGetsHeader) {
  ASSERT_EQ(plan(blisp_chip_bl808, {'B', 'F', 'N'}, 0), FLASH_LAYOUT_OK);
  expect_header(BOOT_HEADER_BL808, 352);
  expect_payload(0x1000, 3);
}

TEST_F(FlashLayout, Bl808RejectsCodeElsewhere) {
  for (size_t address : {0x1u, 0x2000u, 0x23000000u, 0x57FFF000u, 0x57FFFFFFu,
                         0x58000001u, 0x58001000u, 0x58020000u, 0x62020000u}) {
    EXPECT_EQ(plan(blisp_chip_bl808, std::vector<uint8_t>(5000), address),
              FLASH_LAYOUT_HEADER_MISSING)
        << std::hex << address;
  }
}

TEST_F(FlashLayout, Bl808HeaderMatchesSdk) {
  struct bl808_bootheader_t header;
  build_bl808_boot_header(&header, BLISP_CHIP_BL808, kBl808HeaderCodeLength);
  ASSERT_EQ(sizeof(header), kBl808HeaderSize);
  const auto* bytes = reinterpret_cast<const uint8_t*>(&header);
  for (size_t i = 0; i < kBl808HeaderSize; i++) {
    EXPECT_EQ(bytes[i], kBl808Header[i]) << "at offset " << i;
  }
}

// Flash Cube's bl606p boot header config leaves patch_jump_addr1 and _value1 at
// zero. They follow patch_jump_addr0, which is the same for both chips.
TEST_F(FlashLayout, Bl606pHeaderHasNoSecondPatch) {
  struct bl808_bootheader_t header;
  build_bl808_boot_header(&header, BLISP_CHIP_BL606P, kBl808HeaderCodeLength);
  EXPECT_EQ(header.rsvd1[0], 0x20000320u);
  EXPECT_EQ(header.crc32, crc32_calculate(&header, sizeof(header) - 4));

  struct bl808_bootheader_t expected;
  std::memcpy(&expected, kBl808Header, sizeof(expected));
  expected.rsvd1[2] = 0;
  expected.rsvd1[3] = 0;
  fill_crcs(&expected);
  EXPECT_EQ(std::memcmp(&header, &expected, sizeof(header)), 0);
}

TEST_F(FlashLayout, BuildingBl808HeaderKeepsTemplate) {
  struct bl808_bootheader_t before;
  std::memcpy(&before, &bl808_header, sizeof(before));
  struct bl808_bootheader_t header;
  build_bl808_boot_header(&header, BLISP_CHIP_BL808, kBl808HeaderCodeLength);
  EXPECT_EQ(std::memcmp(&before, &bl808_header, sizeof(before)), 0);
}
