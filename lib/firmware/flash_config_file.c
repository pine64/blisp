// SPDX-License-Identifier: MIT
#include "flash_config_file.h"
#include <ctype.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../blisp_context.h"
#include "parse_file.h"

#define SECTION_HEADER "[FLASH_CFG]"
// Maximum line length excludes comments but includes the trailing NUL.
#define LINE_BUFFER_SIZE 256
// Longer than any entry of config_keys, including a separator.
#define KEY_NAME_MAX_BYTES 32

struct config_key {
  const char* name;
  size_t offset;
  size_t size;  // 1 or 2 bytes
};

#define CONFIG_KEY(name, field)                         \
  {name, offsetof(struct bl808_spi_flash_cfg_t, field), \
   sizeof(((struct bl808_spi_flash_cfg_t*)NULL)->field)}

// Flash Cube defines only register commands 0 and 1. Entries 2 and 3 stay zero.
static const struct config_key config_keys[] = {
    CONFIG_KEY("io_mode", ioMode),
    CONFIG_KEY("cont_read_support", cReadSupport),
    CONFIG_KEY("sfctrl_clk_delay", clkDelay),
    CONFIG_KEY("sfctrl_clk_invert", clkInvert),
    CONFIG_KEY("reset_en_cmd", resetEnCmd),
    CONFIG_KEY("reset_cmd", resetCmd),
    CONFIG_KEY("exit_contread_cmd", resetCreadCmd),
    CONFIG_KEY("exit_contread_cmd_size", resetCreadCmdSize),
    CONFIG_KEY("jedecid_cmd", jedecIdCmd),
    CONFIG_KEY("jedecid_cmd_dmy_clk", jedecIdCmdDmyClk),
    CONFIG_KEY("enter_32bits_addr_cmd", enter32BitsAddrCmd),
    // Flash Cube names the exit opcode exit_32bits_addr_clk.
    CONFIG_KEY("exit_32bits_addr_clk", exit32BitsAddrCmd),
    CONFIG_KEY("sector_size", sectorSize),
    CONFIG_KEY("mfg_id", mid),
    CONFIG_KEY("page_size", pageSize),
    CONFIG_KEY("chip_erase_cmd", chipEraseCmd),
    CONFIG_KEY("sector_erase_cmd", sectorEraseCmd),
    CONFIG_KEY("blk32k_erase_cmd", blk32EraseCmd),
    CONFIG_KEY("blk64k_erase_cmd", blk64EraseCmd),
    CONFIG_KEY("write_enable_cmd", writeEnableCmd),
    CONFIG_KEY("page_prog_cmd", pageProgramCmd),
    CONFIG_KEY("qpage_prog_cmd", qpageProgramCmd),
    CONFIG_KEY("qual_page_prog_addr_mode", qppAddrMode),
    CONFIG_KEY("fast_read_cmd", fastReadCmd),
    CONFIG_KEY("fast_read_dmy_clk", frDmyClk),
    CONFIG_KEY("qpi_fast_read_cmd", qpiFastReadCmd),
    CONFIG_KEY("qpi_fast_read_dmy_clk", qpiFrDmyClk),
    CONFIG_KEY("fast_read_do_cmd", fastReadDoCmd),
    CONFIG_KEY("fast_read_do_dmy_clk", frDoDmyClk),
    CONFIG_KEY("fast_read_dio_cmd", fastReadDioCmd),
    CONFIG_KEY("fast_read_dio_dmy_clk", frDioDmyClk),
    CONFIG_KEY("fast_read_qo_cmd", fastReadQoCmd),
    CONFIG_KEY("fast_read_qo_dmy_clk", frQoDmyClk),
    CONFIG_KEY("fast_read_qio_cmd", fastReadQioCmd),
    CONFIG_KEY("fast_read_qio_dmy_clk", frQioDmyClk),
    CONFIG_KEY("qpi_fast_read_qio_cmd", qpiFastReadQioCmd),
    CONFIG_KEY("qpi_fast_read_qio_dmy_clk", qpiFrQioDmyClk),
    CONFIG_KEY("qpi_page_prog_cmd", qpiPageProgramCmd),
    CONFIG_KEY("write_vreg_enable_cmd", writeVregEnableCmd),
    CONFIG_KEY("wel_reg_index", wrEnableIndex),
    CONFIG_KEY("qe_reg_index", qeIndex),
    CONFIG_KEY("busy_reg_index", busyIndex),
    CONFIG_KEY("wel_bit_pos", wrEnableBit),
    CONFIG_KEY("qe_bit_pos", qeBit),
    CONFIG_KEY("busy_bit_pos", busyBit),
    CONFIG_KEY("wel_reg_write_len", wrEnableWriteRegLen),
    CONFIG_KEY("wel_reg_read_len", wrEnableReadRegLen),
    CONFIG_KEY("qe_reg_write_len", qeWriteRegLen),
    CONFIG_KEY("qe_reg_read_len", qeReadRegLen),
    CONFIG_KEY("release_power_down", releasePowerDown),
    CONFIG_KEY("busy_reg_read_len", busyReadRegLen),
    CONFIG_KEY("reg_read_cmd0", readRegCmd[0]),
    CONFIG_KEY("reg_read_cmd1", readRegCmd[1]),
    CONFIG_KEY("reg_write_cmd0", writeRegCmd[0]),
    CONFIG_KEY("reg_write_cmd1", writeRegCmd[1]),
    CONFIG_KEY("enter_qpi_cmd", enterQpi),
    CONFIG_KEY("exit_qpi_cmd", exitQpi),
    CONFIG_KEY("cont_read_code", cReadMode),
    CONFIG_KEY("cont_read_exit_code", cRExit),
    CONFIG_KEY("burst_wrap_cmd", burstWrapCmd),
    CONFIG_KEY("burst_wrap_dmy_clk", burstWrapCmdDmyClk),
    CONFIG_KEY("burst_wrap_data_mode", burstWrapDataMode),
    CONFIG_KEY("burst_wrap_code", burstWrapData),
    CONFIG_KEY("de_burst_wrap_cmd", deBurstWrapCmd),
    CONFIG_KEY("de_burst_wrap_cmd_dmy_clk", deBurstWrapCmdDmyClk),
    CONFIG_KEY("de_burst_wrap_code_mode", deBurstWrapDataMode),
    CONFIG_KEY("de_burst_wrap_code", deBurstWrapData),
    CONFIG_KEY("sector_erase_time", timeEsector),
    CONFIG_KEY("blk32k_erase_time", timeE32k),
    CONFIG_KEY("blk64k_erase_time", timeE64k),
    CONFIG_KEY("page_prog_time", timePagePgm),
    CONFIG_KEY("chip_erase_time", timeCe),
    CONFIG_KEY("power_down_delay", pdDelay),
    CONFIG_KEY("qe_data", qeData),
};
#define CONFIG_KEY_COUNT (sizeof(config_keys) / sizeof(config_keys[0]))

struct parser {
  const char* name;  // Of the input, for messages
  const uint8_t* next;
  const uint8_t* end;
  unsigned int line_number;          // Counted from 1
  unsigned int section_line_number;  // 0 until the section header is found
  // First definition of each key, or zero if missing.
  unsigned int key_line_numbers[CONFIG_KEY_COUNT];
  struct bl808_spi_flash_cfg_t cfg;
};

enum line_status {
  LINE_OK,
  LINE_END_OF_FILE,
  LINE_TOO_LONG,
  LINE_HAS_NUL,
};

enum number_status {
  NUMBER_OK,
  NUMBER_MALFORMED,
  NUMBER_OUT_OF_RANGE,
};

static int read_char(struct parser* parser) {
  return parser->next == parser->end ? EOF : *parser->next++;
}

static enum line_status read_line(struct parser* parser,
                                  char line[LINE_BUFFER_SIZE]) {
  enum line_status status = LINE_OK;
  size_t length = 0;
  bool in_comment = false;
  int c = read_char(parser);
  if (c == EOF) {
    return LINE_END_OF_FILE;
  }
  for (; c != EOF && c != '\n'; c = read_char(parser)) {
    if (c == '#') {
      in_comment = true;
    }
    if (in_comment || status != LINE_OK) {
      continue;
    }
    if (c == '\0') {
      status = LINE_HAS_NUL;
    } else if (length == LINE_BUFFER_SIZE - 1) {
      status = LINE_TOO_LONG;
    } else {
      line[length++] = (char)c;
    }
  }
  line[length] = '\0';
  return status;
}

static char* trim(char* text) {
  while (isspace((unsigned char)*text)) {
    text++;
  }
  size_t length = strlen(text);
  while (length > 0 && isspace((unsigned char)text[length - 1])) {
    length--;
  }
  text[length] = '\0';
  return text;
}

// Reject signs and treat leading zeros as decimal, not octal.
static enum number_status parse_number(const char* text,
                                       uint32_t max,
                                       uint32_t* value) {
  uint32_t base = 10;
  if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
    base = 16;
    text += 2;
  }
  if (*text == '\0') {
    return NUMBER_MALFORMED;
  }

  uint32_t result = 0;
  bool out_of_range = false;
  for (; *text != '\0'; text++) {
    uint32_t digit;
    if (*text >= '0' && *text <= '9') {
      digit = (uint32_t)(*text - '0');
    } else if (base == 16 && isxdigit((unsigned char)*text)) {
      digit = (uint32_t)(tolower((unsigned char)*text) - 'a' + 10);
    } else {
      return NUMBER_MALFORMED;
    }
    if (!out_of_range) {
      result = result * base + digit;
      out_of_range = result > max;
    }
  }
  if (out_of_range) {
    return NUMBER_OUT_OF_RANGE;
  }
  *value = result;
  return NUMBER_OK;
}

static bool find_key(const char* name, size_t* index) {
  for (size_t i = 0; i < CONFIG_KEY_COUNT; i++) {
    if (strcmp(config_keys[i].name, name) == 0) {
      *index = i;
      return true;
    }
  }
  return false;
}

static void store_value(struct bl808_spi_flash_cfg_t* cfg,
                        const struct config_key* key,
                        uint32_t value) {
  uint8_t* field = (uint8_t*)cfg + key->offset;
  if (key->size == sizeof(uint16_t)) {
    uint16_t value_u16 = (uint16_t)value;
    memcpy(field, &value_u16, sizeof(value_u16));
  } else {
    *field = (uint8_t)value;
  }
}

static bool parse_section(struct parser* parser, const char* header) {
  if (strcmp(header, SECTION_HEADER) != 0) {
    blisp_log(BLISP_LOG_ERROR, "%s:%u: unknown section '%s', expected %s",
              parser->name, parser->line_number, header, SECTION_HEADER);
    return false;
  }
  if (parser->section_line_number != 0) {
    blisp_log(BLISP_LOG_ERROR, "%s:%u: duplicate section %s, first on line %u",
              parser->name, parser->line_number, SECTION_HEADER,
              parser->section_line_number);
    return false;
  }
  parser->section_line_number = parser->line_number;
  return true;
}

static bool parse_key_value(struct parser* parser, char* line) {
  char* separator = strchr(line, '=');
  if (separator == NULL) {
    blisp_log(BLISP_LOG_ERROR, "%s:%u: expected 'key=value', got '%s'",
              parser->name, parser->line_number, line);
    return false;
  }
  *separator = '\0';
  const char* name = trim(line);
  const char* text = trim(separator + 1);
  if (*name == '\0') {
    blisp_log(BLISP_LOG_ERROR, "%s:%u: missing key before '=%s'", parser->name,
              parser->line_number, text);
    return false;
  }
  if (parser->section_line_number == 0) {
    blisp_log(BLISP_LOG_ERROR, "%s:%u: key '%s' is before the %s section",
              parser->name, parser->line_number, name, SECTION_HEADER);
    return false;
  }

  size_t index;
  if (!find_key(name, &index)) {
    blisp_log(BLISP_LOG_ERROR, "%s:%u: unknown key '%s'", parser->name,
              parser->line_number, name);
    return false;
  }
  if (parser->key_line_numbers[index] != 0) {
    blisp_log(BLISP_LOG_ERROR,
              "%s:%u: duplicate key '%s', first set on line %u", parser->name,
              parser->line_number, name, parser->key_line_numbers[index]);
    return false;
  }

  const struct config_key* key = &config_keys[index];
  uint32_t max = key->size == sizeof(uint16_t) ? UINT16_MAX : UINT8_MAX;
  uint32_t value = 0;
  switch (parse_number(text, max, &value)) {
    case NUMBER_OK:
      break;
    case NUMBER_MALFORMED:
      blisp_log(BLISP_LOG_ERROR,
                "%s:%u: value '%s' of key '%s' is not a decimal or 0x "
                "prefixed hexadecimal number",
                parser->name, parser->line_number, text, name);
      return false;
    case NUMBER_OUT_OF_RANGE:
      blisp_log(BLISP_LOG_ERROR,
                "%s:%u: value '%s' of key '%s' is out of range, the maximum is "
                "%u (0x%X)",
                parser->name, parser->line_number, text, name,
                (unsigned int)max, (unsigned int)max);
      return false;
  }

  store_value(&parser->cfg, key, value);
  parser->key_line_numbers[index] = parser->line_number;
  return true;
}

static bool check_all_keys_set(const struct parser* parser) {
  if (parser->section_line_number == 0) {
    blisp_log(BLISP_LOG_ERROR, "%s: no %s section", parser->name,
              SECTION_HEADER);
    return false;
  }
  char missing[CONFIG_KEY_COUNT * KEY_NAME_MAX_BYTES + 1];
  size_t length = 0;
  for (size_t i = 0; i < CONFIG_KEY_COUNT; i++) {
    if (parser->key_line_numbers[i] == 0) {
      length += (size_t)snprintf(missing + length, KEY_NAME_MAX_BYTES, " %s",
                                 config_keys[i].name);
    }
  }
  if (length != 0) {
    blisp_log(BLISP_LOG_ERROR, "%s: missing keys:%s", parser->name, missing);
    return false;
  }
  return true;
}

static bool parse_lines(struct parser* parser) {
  char buffer[LINE_BUFFER_SIZE];
  for (;;) {
    enum line_status status = read_line(parser, buffer);
    if (status == LINE_END_OF_FILE) {
      return true;
    }
    parser->line_number++;
    if (status == LINE_TOO_LONG) {
      blisp_log(BLISP_LOG_ERROR, "%s:%u: line is longer than %d characters",
                parser->name, parser->line_number, LINE_BUFFER_SIZE - 1);
      return false;
    }
    if (status == LINE_HAS_NUL) {
      blisp_log(BLISP_LOG_ERROR,
                "%s:%u: line has a NUL character, is this a text file?",
                parser->name, parser->line_number);
      return false;
    }

    char* line = trim(buffer);
    if (*line == '\0') {
      continue;
    }
    bool ok = *line == '[' ? parse_section(parser, line)
                           : parse_key_value(parser, line);
    if (!ok) {
      return false;
    }
  }
}

blisp_return_t blisp_flash_config_parse_bytes(
    const char* name,
    const uint8_t* data,
    size_t size_bytes,
    struct bl808_spi_flash_cfg_t* cfg) {
  struct parser parser = {.name = name, .next = data, .end = data + size_bytes};
  if (!parse_lines(&parser) || !check_all_keys_set(&parser)) {
    return BLISP_ERR_INVALID_FILE;
  }
  *cfg = parser.cfg;
  return BLISP_OK;
}

blisp_return_t flash_config_file_parse(const char* file_path_on_disk,
                                       struct bl808_spi_flash_cfg_t* cfg) {
  FILE* file = fopen(file_path_on_disk, "r");
  if (file == NULL) {
    blisp_log(BLISP_LOG_ERROR,
              "Could not open flash config file %s for reading",
              file_path_on_disk);
    return BLISP_ERR_CANT_OPEN_FILE;
  }

  uint8_t* contents = NULL;
  size_t size_bytes = 0;
  int read_result = blisp_read_stream(file, &contents, &size_bytes);
  fclose(file);
  if (read_result != 0) {
    blisp_log(BLISP_LOG_ERROR, "Could not read flash config file %s",
              file_path_on_disk);
    return BLISP_ERR_UNKNOWN;
  }

  blisp_return_t ret = blisp_flash_config_parse_bytes(
      file_path_on_disk, contents, size_bytes, cfg);
  free(contents);
  // The CLI's exit code for a rejected config file.
  return ret == BLISP_ERR_INVALID_FILE ? BLISP_ERR_UNKNOWN : ret;
}
