// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>
#include "flash_config_file.h"

using Bytes = std::vector<uint8_t>;

static const char kTestConf[] =
    SOURCE_DIR "/lib/tests/data/test.conf";

// Reference: Flash Cube chips/bl808/efuse_bootheader/flash_para.bin.
// Use the literal test.conf values for ioMode and clkInvert (offsets 0 and 3)
// rather than the generated values 0x11 and 0x01.
static const Bytes kFlashPara = {
    0x04, 0x00, 0x01, 0x3f, 0x66, 0x99, 0xff, 0x03, 0x9f, 0x00, 0xb7, 0xe9,
    0x04, 0xef, 0x00, 0x01, 0xc7, 0x20, 0x52, 0xd8, 0x06, 0x02, 0x32, 0x00,
    0x0b, 0x01, 0x0b, 0x01, 0x3b, 0x01, 0xbb, 0x00, 0x6b, 0x01, 0xeb, 0x02,
    0xeb, 0x02, 0x02, 0x50, 0x00, 0x01, 0x00, 0x01, 0x01, 0x00, 0x00, 0x01,
    0x01, 0x01, 0xab, 0x01, 0x05, 0x35, 0x00, 0x00, 0x01, 0x31, 0x00, 0x00,
    0x38, 0xff, 0xff, 0xff, 0x77, 0x03, 0x02, 0x40, 0x77, 0x03, 0x02, 0xf0,
    0x90, 0x01, 0x40, 0x06, 0xd0, 0x07, 0x05, 0x00, 0xe8, 0x80, 0x03, 0x00};

static Bytes to_bytes(const struct bl808_spi_flash_cfg_t& cfg) {
  const uint8_t* data = reinterpret_cast<const uint8_t*>(&cfg);
  return Bytes(data, data + sizeof(cfg));
}

static blisp_return_t parse_file(const char* path,
                                 struct bl808_spi_flash_cfg_t* cfg) {
  uint8_t* contents = nullptr;
  size_t size_bytes = 0;
  blisp_return_t ret =
      blisp_read_flash_config_file(path, &contents, &size_bytes);
  if (ret == BLISP_OK) {
    ret = blisp_flash_config_parse_bytes(path, contents, size_bytes, cfg);
  }
  std::free(contents);
  return ret;
}

static std::string read_test_conf() {
  std::ifstream file(kTestConf, std::ios::binary);
  std::stringstream text;
  text << file.rdbuf();
  return text.str();
}

static void replace_all(std::string& text,
                        const std::string& from,
                        const std::string& to) {
  size_t position = 0;
  while ((position = text.find(from, position)) != std::string::npos) {
    text.replace(position, from.size(), to);
    position += to.size();
  }
}

class FlashConfigFile : public ::testing::Test {
 protected:
  // Use a separate file per test for parallel CTest runs.
  std::string path =
      ::testing::TempDir() + "blisp_" +
      ::testing::UnitTest::GetInstance()->current_test_info()->name() + ".conf";
  std::string conf = read_test_conf();
  struct bl808_spi_flash_cfg_t cfg = {};
  std::string error;

  void SetUp() override { ASSERT_FALSE(conf.empty()); }
  void TearDown() override { std::remove(path.c_str()); }

  void replace_line(const std::string& from, const std::string& to) {
    size_t position = conf.find("\n" + from + "\n");
    ASSERT_NE(position, std::string::npos) << from;
    conf.replace(position + 1, from.size(), to);
  }

  static size_t line_number(const std::string& text, const std::string& line) {
    std::istringstream stream(text);
    std::string current;
    for (size_t number = 1; std::getline(stream, current); number++) {
      if (current == line) {
        return number;
      }
    }
    ADD_FAILURE() << "No line " << line;
    return 0;
  }

  blisp_return_t parse(const std::string& text) {
    std::ofstream(path, std::ios::binary) << text;
    ::testing::internal::CaptureStderr();
    blisp_return_t ret = parse_file(path.c_str(), &cfg);
    error = ::testing::internal::GetCapturedStderr();
    return ret;
  }

  // A parse failure must leave the output buffer unchanged.
  void expect_rejected(const std::string& text,
                       const std::vector<std::string>& parts) {
    memset(&cfg, 0xA5, sizeof(cfg));
    EXPECT_EQ(parse(text), BLISP_ERR_INVALID_FILE);
    EXPECT_EQ(to_bytes(cfg), Bytes(sizeof(cfg), 0xA5));
    EXPECT_NE(error.find(path), std::string::npos) << error;
    for (const std::string& part : parts) {
      EXPECT_NE(error.find(part), std::string::npos)
          << "No '" << part << "' in: " << error;
    }
  }

  void expect_line_rejected(const std::string& from,
                            const std::string& to,
                            const std::vector<std::string>& parts) {
    replace_line(from, to);
    std::string location =
        path + ":" + std::to_string(line_number(conf, to)) + ":";
    std::vector<std::string> all_parts = parts;
    all_parts.push_back(location);
    expect_rejected(conf, all_parts);
  }
};

TEST_F(FlashConfigFile, MatchesVendorOutput) {
  ASSERT_EQ(parse_file(kTestConf, &cfg), BLISP_OK);
  EXPECT_EQ(to_bytes(cfg), kFlashPara);
}

// Distinct values expose swapped fields. Offsets follow spi_flash_cfg_type
// in SDK drivers/lhal/src/flash/bflb_sflash.h.
TEST_F(FlashConfigFile, EveryKeySetsItsOwnField) {
  const std::vector<std::pair<std::string, size_t>> u8_keys = {
      {"io_mode", 0},
      {"cont_read_support", 1},
      {"sfctrl_clk_delay", 2},
      {"sfctrl_clk_invert", 3},
      {"reset_en_cmd", 4},
      {"reset_cmd", 5},
      {"exit_contread_cmd", 6},
      {"exit_contread_cmd_size", 7},
      {"jedecid_cmd", 8},
      {"jedecid_cmd_dmy_clk", 9},
      {"enter_32bits_addr_cmd", 10},
      {"exit_32bits_addr_clk", 11},
      {"sector_size", 12},
      {"mfg_id", 13},
      {"chip_erase_cmd", 16},
      {"sector_erase_cmd", 17},
      {"blk32k_erase_cmd", 18},
      {"blk64k_erase_cmd", 19},
      {"write_enable_cmd", 20},
      {"page_prog_cmd", 21},
      {"qpage_prog_cmd", 22},
      {"qual_page_prog_addr_mode", 23},
      {"fast_read_cmd", 24},
      {"fast_read_dmy_clk", 25},
      {"qpi_fast_read_cmd", 26},
      {"qpi_fast_read_dmy_clk", 27},
      {"fast_read_do_cmd", 28},
      {"fast_read_do_dmy_clk", 29},
      {"fast_read_dio_cmd", 30},
      {"fast_read_dio_dmy_clk", 31},
      {"fast_read_qo_cmd", 32},
      {"fast_read_qo_dmy_clk", 33},
      {"fast_read_qio_cmd", 34},
      {"fast_read_qio_dmy_clk", 35},
      {"qpi_fast_read_qio_cmd", 36},
      {"qpi_fast_read_qio_dmy_clk", 37},
      {"qpi_page_prog_cmd", 38},
      {"write_vreg_enable_cmd", 39},
      {"wel_reg_index", 40},
      {"qe_reg_index", 41},
      {"busy_reg_index", 42},
      {"wel_bit_pos", 43},
      {"qe_bit_pos", 44},
      {"busy_bit_pos", 45},
      {"wel_reg_write_len", 46},
      {"wel_reg_read_len", 47},
      {"qe_reg_write_len", 48},
      {"qe_reg_read_len", 49},
      {"release_power_down", 50},
      {"busy_reg_read_len", 51},
      {"reg_read_cmd0", 52},
      {"reg_read_cmd1", 53},
      {"reg_write_cmd0", 56},
      {"reg_write_cmd1", 57},
      {"enter_qpi_cmd", 60},
      {"exit_qpi_cmd", 61},
      {"cont_read_code", 62},
      {"cont_read_exit_code", 63},
      {"burst_wrap_cmd", 64},
      {"burst_wrap_dmy_clk", 65},
      {"burst_wrap_data_mode", 66},
      {"burst_wrap_code", 67},
      {"de_burst_wrap_cmd", 68},
      {"de_burst_wrap_cmd_dmy_clk", 69},
      {"de_burst_wrap_code_mode", 70},
      {"de_burst_wrap_code", 71},
      {"power_down_delay", 82},
      {"qe_data", 83},
  };
  const std::vector<std::pair<std::string, size_t>> u16_keys = {
      {"page_size", 14},         {"sector_erase_time", 72},
      {"blk32k_erase_time", 74}, {"blk64k_erase_time", 76},
      {"page_prog_time", 78},    {"chip_erase_time", 80},
  };

  std::string text = "[FLASH_CFG]\n";
  Bytes expected(sizeof(cfg), 0);
  for (const auto& key : u8_keys) {
    expected[key.second] = static_cast<uint8_t>(key.second + 100);
    text += key.first + "=" + std::to_string(key.second + 100) + "\n";
  }
  for (const auto& key : u16_keys) {
    size_t high = key.second + 101;
    expected[key.second] = static_cast<uint8_t>(key.second + 100);
    expected[key.second + 1] = static_cast<uint8_t>(high);
    text +=
        key.first + "=" + std::to_string(high * 256 + key.second + 100) + "\n";
  }
  ASSERT_EQ(parse(text), BLISP_OK) << error;
  EXPECT_EQ(to_bytes(cfg), expected);
}

TEST_F(FlashConfigFile, AcceptsCrLf) {
  replace_all(conf, "\n", "\r\n");
  ASSERT_EQ(parse(conf), BLISP_OK) << error;
  EXPECT_EQ(to_bytes(cfg), kFlashPara);
}

TEST_F(FlashConfigFile, AcceptsWhitespaceAndComments) {
  replace_line("[FLASH_CFG]", "  [FLASH_CFG]\t# section");
  replace_line("io_mode=0x04", "\t io_mode \t=  0x04  ");
  replace_line("mfg_id=0xef", "mfg_id=0xef#comment with = and [brackets]");
  replace_line("qe_data=0",
               "   \n\t# " + std::string(5000, 'x') + "\nqe_data=0");
  ASSERT_EQ(parse(conf), BLISP_OK) << error;
  EXPECT_EQ(to_bytes(cfg), kFlashPara);
}

TEST_F(FlashConfigFile, AcceptsMissingFinalNewline) {
  while (conf.back() == '\n') {
    conf.pop_back();
  }
  ASSERT_EQ(parse(conf), BLISP_OK) << error;
  EXPECT_EQ(to_bytes(cfg), kFlashPara);
}

TEST_F(FlashConfigFile, AcceptsDecimalAndHexUpToTheFieldMaximum) {
  replace_line("mfg_id=0xef", "mfg_id=255");
  replace_line("reset_cmd=0x99", "reset_cmd=0XfF");
  replace_line("page_size=256", "page_size=65535");
  replace_line("sector_erase_time=400", "sector_erase_time=0xFFFF");
  // Leading zeros do not select octal.
  replace_line("sector_size=4", "sector_size=010");
  ASSERT_EQ(parse(conf), BLISP_OK) << error;
  EXPECT_EQ(cfg.mid, 255);
  EXPECT_EQ(cfg.resetCmd, 255);
  EXPECT_EQ(cfg.pageSize, 65535);
  EXPECT_EQ(cfg.timeEsector, 65535);
  EXPECT_EQ(cfg.sectorSize, 10);
}

TEST_F(FlashConfigFile, RejectsMissingFile) {
  ::testing::internal::CaptureStderr();
  EXPECT_EQ(parse_file(path.c_str(), &cfg),
            BLISP_ERR_CANT_OPEN_FILE);
  error = ::testing::internal::GetCapturedStderr();
  EXPECT_NE(error.find(path), std::string::npos) << error;
}

TEST_F(FlashConfigFile, RejectsLineWithoutSeparator) {
  expect_line_rejected("mfg_id=0xef", "mfg_id 0xef", {"mfg_id 0xef"});
}

TEST_F(FlashConfigFile, RejectsLineWithoutKey) {
  expect_line_rejected("mfg_id=0xef", "=0xef", {"missing key"});
}

TEST_F(FlashConfigFile, RejectsMalformedNumbers) {
  const std::string valid = conf;
  for (const char* value : {"", "0x", "x12", "12h", "0xfg", "-1", "+1", "1 2",
                            "1=2", "1.5", "ef", "0x 1"}) {
    SCOPED_TRACE(value);
    conf = valid;
    expect_line_rejected(
        "mfg_id=0xef", std::string("mfg_id=") + value,
        {"'mfg_id'", std::string("'") + value + "'", "not a decimal"});
  }
}

TEST_F(FlashConfigFile, RejectsValuesOutOfRange) {
  const std::string valid = conf;
  // The final value would wrap to 1 in a 32-bit accumulator.
  for (const char* value : {"256", "0x100", "4294967297"}) {
    SCOPED_TRACE(value);
    conf = valid;
    expect_line_rejected("mfg_id=0xef", std::string("mfg_id=") + value,
                         {"'mfg_id'", value, "out of range", "255"});
  }
  for (const char* value : {"65536", "0x10000"}) {
    SCOPED_TRACE(value);
    conf = valid;
    expect_line_rejected("page_size=256", std::string("page_size=") + value,
                         {"'page_size'", value, "out of range", "65535"});
  }
}

TEST_F(FlashConfigFile, RejectsDuplicateKey) {
  // Repeated keys are invalid even if the values match.
  size_t first_line = line_number(conf, "mfg_id=0xef");
  expect_line_rejected(
      "qe_data=0", "mfg_id = 0xef",
      {"duplicate", "'mfg_id'", "line " + std::to_string(first_line)});
}

TEST_F(FlashConfigFile, RejectsUnknownKey) {
  expect_line_rejected("mfg_id=0xef", "mfg_idx=0xef",
                       {"unknown key", "'mfg_idx'"});
}

TEST_F(FlashConfigFile, RejectsUnknownSection) {
  expect_line_rejected("[FLASH_CFG]", "[EFUSE_CFG]",
                       {"unknown section", "[EFUSE_CFG]"});
}

TEST_F(FlashConfigFile, RejectsDuplicateSection) {
  expect_rejected(conf + "[FLASH_CFG]\n", {"duplicate section"});
}

TEST_F(FlashConfigFile, RejectsKeyBeforeSection) {
  expect_rejected("mfg_id=0xef\n" + conf, {":1:", "'mfg_id'", "before"});
}

TEST_F(FlashConfigFile, ListsAllMissingKeys) {
  replace_line("mfg_id=0xef", "");
  replace_line("qe_data=0", "#qe_data=0");
  expect_rejected(conf, {"missing keys: mfg_id qe_data\n"});
}

TEST_F(FlashConfigFile, RejectsFileWithoutSection) {
  expect_rejected("", {"no [FLASH_CFG] section"});
  expect_rejected("# only a comment\n", {"no [FLASH_CFG] section"});
}

TEST_F(FlashConfigFile, RejectsOverlongLine) {
  expect_rejected("[FLASH_CFG]\nmfg_id=" + std::string(5000, '0') + "1\n",
                  {":2:", "longer than"});
}

TEST_F(FlashConfigFile, RejectsNulCharacter) {
  // An embedded NUL could hide trailing input.
  expect_rejected(std::string("[FLASH_CFG]\nmfg_id=1") + '\0' + "2\n",
                  {":2:", "NUL"});
}
