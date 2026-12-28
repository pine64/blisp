// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <string>
#include <tuple>
#include <utility>
#include "fake_serial_port.h"

extern "C" {
#include <libserialport.h>
#include "blisp_context.h"
#include "blisp_session.h"
#include "blisp_sha256.h"
#include "blisp_struct.h"
}

// Command IDs, payloads and replies in this file come from the Bouffalo SDK,
// examples/boot2_isp/bflb_eflash_loader_cmds.{c,h}, not from blisp.
static constexpr uint8_t kGetBootInfo = 0x10;
static constexpr uint8_t kLoadBootHeader = 0x11;
static constexpr uint8_t kLoadSegmentHeader = 0x17;
static constexpr uint8_t kLoadSegmentData = 0x18;
static constexpr uint8_t kCheckImage = 0x19;
static constexpr uint8_t kRunImage = 0x1A;
static constexpr uint8_t kReset = 0x21;
static constexpr uint8_t kSetClock = 0x22;
static constexpr uint8_t kFlashErase = 0x30;
static constexpr uint8_t kFlashWrite = 0x31;
static constexpr uint8_t kFlashRead = 0x32;
static constexpr uint8_t kReadJedecId = 0x36;
static constexpr uint8_t kFlashWriteCheck = 0x3A;
static constexpr uint8_t kSetFlashPara = 0x3B;
static constexpr uint8_t kChipErase = 0x3C;
static constexpr uint8_t kXipReadSha = 0x3E;
static constexpr uint8_t kMemoryWrite = 0x50;
static constexpr uint8_t kXipReadStart = 0x60;
static constexpr uint8_t kXipReadFinish = 0x61;

static constexpr uint16_t kChipError = 0x0103;
static constexpr uint32_t kSectorSize = 0x1000;
static constexpr uint32_t kBlockSize = 0x10000;
static constexpr uint32_t kFlashSize = 0x100000;

// Session tests need only these parts of blisp_firmware.h. Defining them here
// keeps the linker from using the library's parser.
struct blisp_firmware {
  enum blisp_chip_type chip;
  struct blisp_firmware_layout layout;
  Bytes header;
  Bytes payload;
};

static blisp_return_t config_parse_result = BLISP_OK;
static std::string parsed_config_name;

extern "C" {
struct blisp_firmware_layout blisp_firmware_get_layout(
    const struct blisp_firmware* firmware) {
  return firmware->layout;
}
const uint8_t* blisp_firmware_get_header(
    const struct blisp_firmware* firmware) {
  return firmware->header.empty() ? nullptr : firmware->header.data();
}
const uint8_t* blisp_firmware_get_payload(
    const struct blisp_firmware* firmware) {
  return firmware->payload.empty() ? nullptr : firmware->payload.data();
}
enum blisp_chip_type blisp_firmware_get_chip(
    const struct blisp_firmware* firmware) {
  return firmware->chip;
}
blisp_return_t blisp_flash_config_parse(const char* name,
                                        const uint8_t* data,
                                        size_t size_bytes,
                                        struct bl808_spi_flash_cfg_t* config) {
  parsed_config_name = name ? name : "";
  if (config_parse_result == BLISP_OK) {
    EXPECT_EQ(size_bytes, sizeof(*config));
    memcpy(config, data, sizeof(*config));
  }
  return config_parse_result;
}
}

// A BootROM or flash loader behind a fake serial port.
struct FakeChip {
  enum class State { kUnsynced, kRom, kLoaderUnsynced, kLoader };

  FakeChip(FakeSerialPort& serial_port, enum blisp_chip_type chip_type)
      : port(serial_port), type(chip_type) {
    port.on_handshake = [this] { return handshake(); };
    port.on_command = [this](const SentCommand& command) {
      Bytes reply = run(command);
      if (on_command) {
        on_command(command, reply);
      }
      return reply;
    };
  }

  Bytes handshake() {
    handshake_count++;
    if (ignore_handshake) {
      return {};
    }
    if (state == State::kUnsynced) {
      state = State::kRom;
    } else if (state == State::kLoaderUnsynced) {
      state = State::kLoader;
    }
    return ok_response();
  }

  // bflb_bootrom_cmd_get_bootinfo: version and 20 bytes of OTP data. Values
  // from Flash Cube User Guide section 5. A loader reports 255.255.255.255.
  Bytes boot_info() const {
    Bytes info = {0x01, 0x00, 0x16, 0x06, 0x00, 0x00, 0x01, 0x00,
                  0x27, 0x92, 0x80, 0x01, 0x5e, 0x64, 0xde, 0x05,
                  0xb9, 0x18, 0x19, 0x00, 0x0f, 0x75, 0x80, 0x10};
    if (state == State::kLoader) {
      std::fill_n(info.begin(), 4, 0xFF);
    }
    return info;
  }

  Bytes run(const SentCommand& command) {
    if (state == State::kUnsynced || state == State::kLoaderUnsynced) {
      return {};
    }
    const Bytes& payload = command.payload;
    switch (command.id) {
      case kGetBootInfo:
        return ok_response(boot_info());
      case kLoadSegmentHeader:
        return ok_response(payload);
      case kLoadSegmentData:
        uploaded.insert(uploaded.end(), payload.begin(), payload.end());
        return ok_response();
      case kRunImage:
        state = State::kLoaderUnsynced;
        return ok_response();
      case kMemoryWrite:
        // blisp starts the BL70x loader with a system reset, which cannot
        // acknowledge.
        if (type == BLISP_CHIP_BL70X && read_u32(payload, 0) == 0x40000018) {
          state = State::kLoaderUnsynced;
          return {};
        }
        return ok_response();
      case kReadJedecId:
        return ok_response(jedec_reply);
      case kFlashErase:
        erase(read_u32(payload, 0), read_u32(payload, 4));
        return ok_response();
      case kFlashWrite:
        for (size_t i = 4; i < payload.size(); i++) {
          flash.at(read_u32(payload, 0) + i - 4) &= payload[i];
        }
        return ok_response();
      case kFlashRead: {
        auto start = flash.begin() + read_u32(payload, 0);
        return ok_response(Bytes(start, start + read_u32(payload, 4)));
      }
      case kXipReadSha: {
        Bytes digest(BLISP_SHA256_SIZE);
        blisp_sha256_calculate(&flash.at(read_u32(payload, 0)),
                               read_u32(payload, 4), digest.data());
        return ok_response(digest);
      }
      default:
        return ok_response();
    }
  }

  // The end address is inclusive.
  void erase(uint32_t start, uint32_t end) {
    erased.emplace_back(start, end);
    size_t limit = std::min<size_t>(
        flash.size(), (size_t{end} / kSectorSize + 1) * kSectorSize);
    for (size_t i = start / kSectorSize * kSectorSize; i < limit; i++) {
      flash[i] = 0xFF;
    }
  }

  // Without segment data, whose count depends on the platform
  Bytes command_ids() const {
    Bytes ids;
    for (const SentCommand& command : port.commands) {
      if (command.id != kLoadSegmentData || ids.back() != kLoadSegmentData) {
        ids.push_back(command.id);
      }
    }
    return ids;
  }

  size_t count(uint8_t id) const {
    return static_cast<size_t>(
        std::count_if(port.commands.begin(), port.commands.end(),
                      [id](const SentCommand& c) { return c.id == id; }));
  }

  FakeSerialPort& port;
  enum blisp_chip_type type;
  State state = State::kUnsynced;
  bool ignore_handshake = false;
  int handshake_count = 0;
  // bflb_eflash_loader_cmd_read_jedec_id: three ID bytes, then 0x80. Pinecil
  // V2, Macronix 8 Mbit.
  Bytes jedec_reply = {0xc2, 0x20, 0x14, 0x80};
  Bytes uploaded;
  Bytes flash = Bytes(kFlashSize, 0xC3);
  std::vector<std::pair<uint32_t, uint32_t>> erased;
  // Runs after a command takes effect and may replace the reply.
  std::function<void(const SentCommand&, Bytes&)> on_command;
};

using Progress = std::tuple<blisp_stage_t, uint32_t, uint32_t>;

class Session : public ::testing::Test {
 protected:
  void TearDown() override { close_connection(); }

  void close_connection() {
    blisp_session_close(session);
    session = nullptr;
    // Every function must restore the callbacks it replaced.
    EXPECT_EQ(blisp_context_swap(nullptr), nullptr);
    if (chip) {
      EXPECT_EQ(chip->port.open_count, 0);
      chip->port = FakeSerialPort();
    }
  }

  struct blisp_callbacks callbacks() {
    struct blisp_callbacks result = {};
    result.user_data = this;
    result.log = [](void* self, blisp_log_level_t level, const char* message) {
      static_cast<Session*>(self)->logs.emplace_back(level, message);
    };
    result.progress = [](void* self, blisp_stage_t stage, uint32_t done,
                         uint32_t total) {
      static_cast<Session*>(self)->progress.emplace_back(stage, done, total);
    };
    result.is_cancelled = [](void* self) {
      return static_cast<Session*>(self)->is_cancelled;
    };
    return result;
  }

  blisp_return_t open(enum blisp_chip_type type, const char* port_name) {
    struct blisp_session_options options = {};
    options.chip = type;
    options.port_name = port_name;
    options.baud_rate = 460800;
    options.callbacks = callbacks();
    return blisp_session_open(&options, &session);
  }

  // Open a session on a chip that waits for a handshake.
  void connect(enum blisp_chip_type type) {
    const char* name = type == BLISP_CHIP_BL60X ? "uart" : "usb-isp";
    chip = std::make_unique<FakeChip>(fake_named_port(name), type);
    if (type == BLISP_CHIP_BL808) {
      // Winbond W25Q80, in the BL808 SDK flash table (bflb_sf_cfg.c)
      chip->jedec_reply = {0xef, 0x40, 0x14, 0x80};
    }
    ASSERT_EQ(open(type, name), BLISP_OK);
  }

  void connect_and_prepare(enum blisp_chip_type type) {
    connect(type);
    struct blisp_flash_options options = {};
    options.allow_default = type == BLISP_CHIP_BL808;
    ASSERT_EQ(blisp_session_prepare(session, &options), BLISP_OK);
    chip->port.commands.clear();
    logs.clear();
    progress.clear();
  }

  struct blisp_session_info info() {
    struct blisp_session_info result = {};
    EXPECT_EQ(blisp_session_get_info(session, &result), BLISP_OK);
    return result;
  }

  bool has_log(blisp_log_level_t level, const std::string& message) const {
    return std::find(logs.begin(), logs.end(),
                     std::make_pair(level, message)) != logs.end();
  }

  // Cancel once the chip has received `id` for the `index`th time (from one).
  void cancel_on(uint8_t id, size_t index, bool lose_reply = false) {
    chip->on_command = [this, id, index, lose_reply](const SentCommand& command,
                                                     Bytes& reply) {
      if (command.id == id && chip->count(id) == index) {
        is_cancelled = true;
        if (lose_reply) {
          reply.clear();
        }
      }
    };
  }

  static bool store_data(void* user_data, const uint8_t* data, uint32_t size) {
    Session& self = *static_cast<Session*>(user_data);
    self.block_sizes.push_back(size);
    self.received.insert(self.received.end(), data, data + size);
    return self.accept_data;
  }

  blisp_return_t read(uint32_t address, uint32_t size) {
    return blisp_session_read(session, address, size, store_data, this,
                              &verified);
  }

  blisp_return_t write(uint32_t address, const Bytes& data) {
    return blisp_session_write(session, address, data.data(),
                               static_cast<uint32_t>(data.size()), &verified);
  }

  std::unique_ptr<FakeChip> chip;
  struct blisp_session* session = nullptr;
  bool is_cancelled = false;
  std::vector<std::pair<blisp_log_level_t, std::string>> logs;
  std::vector<Progress> progress;
  std::vector<uint32_t> block_sizes;
  Bytes received;
  bool accept_data = true;
  bool verified = false;
};

static Bytes test_data(size_t size) {
  Bytes data(size);
  for (size_t i = 0; i < size; i++) {
    data[i] = static_cast<uint8_t>(i ^ (i >> 8) * 7);
  }
  return data;
}

static Bytes flash_loader(const struct blisp_chip& chip) {
  uint8_t* data = nullptr;
  int64_t size = chip.load_eflash_loader(0, &data);
  Bytes loader(data, data + size);
  free(data);
  return loader;
}

TEST_F(Session, OpenRejectsBadArguments) {
  EXPECT_EQ(open(BLISP_CHIP_BL61X, "uart"), BLISP_ERR_INVALID_CHIP_TYPE);
  EXPECT_TRUE(has_log(BLISP_LOG_ERROR, "Chip type is invalid."));
  EXPECT_EQ(open(BLISP_CHIP_BL60X, "missing"), BLISP_ERR_CANT_OPEN_DEVICE);
  EXPECT_EQ(open(BLISP_CHIP_BL60X, nullptr), BLISP_ERR_NO_AUTO_FIND_AVAILABLE);
  EXPECT_EQ(session, nullptr);

  struct blisp_session_options options = {};
  EXPECT_EQ(blisp_session_open(&options, nullptr), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_open(nullptr, &session), BLISP_ERR_INVALID_COMMAND);
}

TEST_F(Session, OpensTheFirstUsbBootloader) {
  fake_list_result = SP_OK;
  fake_listed_ports = {{"uart", true, "CP2102", true, 0x10C4, 0xEA60}};
  EXPECT_EQ(open(BLISP_CHIP_BL70X, nullptr), BLISP_ERR_DEVICE_NOT_FOUND);
  EXPECT_TRUE(has_log(BLISP_LOG_ERROR, "Device not found"));

  fake_listed_ports.push_back({"usb-isp", false, "", true, 0xFFFF, 0xFFFF});
  ASSERT_EQ(open(BLISP_CHIP_BL70X, nullptr), BLISP_OK);
  EXPECT_EQ(fake_named_port("usb-isp").open_count, 1);
  EXPECT_EQ(fake_open_list_count, 0);
  blisp_session_close(session);
  session = nullptr;
  EXPECT_EQ(fake_named_port("usb-isp").open_count, 0);
  fake_list_result = SP_ERR_SUPP;
}

TEST_F(Session, PreparesBl60xThroughItsLoader) {
  connect(BLISP_CHIP_BL60X);
  ASSERT_EQ(blisp_session_prepare(session, nullptr), BLISP_OK);
  EXPECT_EQ(chip->command_ids(),
            (Bytes{kGetBootInfo, kGetBootInfo, kLoadBootHeader,
                   kLoadSegmentHeader, kLoadSegmentData, kCheckImage, kRunImage,
                   kReadJedecId}));
  EXPECT_EQ(chip->uploaded, flash_loader(blisp_chip_bl60x));
  EXPECT_EQ(chip->handshake_count, 2);

  const auto loader_size = static_cast<uint32_t>(chip->uploaded.size());
  EXPECT_EQ(progress.front(), Progress(BLISP_STAGE_PREPARE, 0, loader_size));
  EXPECT_EQ(progress.back(),
            Progress(BLISP_STAGE_PREPARE, loader_size, loader_size));

  struct blisp_session_info result = info();
  EXPECT_TRUE(result.boot_rom_version_known);
  EXPECT_EQ(Bytes(result.boot_rom_version, result.boot_rom_version + 4),
            (Bytes{0x01, 0x00, 0x16, 0x06}));
  ASSERT_EQ(result.chip_id_size_bytes, 6);
  EXPECT_EQ(Bytes(result.chip_id, result.chip_id + 6),
            (Bytes{0x5e, 0x64, 0xde, 0x05, 0xb9, 0x18}));
  EXPECT_TRUE(result.jedec_id_known);
  EXPECT_EQ(Bytes(result.jedec_id, result.jedec_id + 3),
            (Bytes{0xc2, 0x20, 0x14}));
  EXPECT_EQ(result.capacity_bytes, 1024u * 1024);
  EXPECT_EQ(result.sector_size_bytes, 4096u);
  EXPECT_TRUE(has_log(BLISP_LOG_INFO,
                      "BootROM version 1.0.22.6, ChipID: 5E64DE05B918"));
  for (const auto& log : logs) {
    EXPECT_EQ(log.second.find('\n'), std::string::npos) << log.second;
  }
}

TEST_F(Session, PreparesBl70xThroughItsLoader) {
  connect(BLISP_CHIP_BL70X);
  ASSERT_EQ(blisp_session_prepare(session, nullptr), BLISP_OK);
  EXPECT_EQ(chip->command_ids(),
            (Bytes{kGetBootInfo, kGetBootInfo, kLoadBootHeader,
                   kLoadSegmentHeader, kLoadSegmentData, kCheckImage,
                   kMemoryWrite, kMemoryWrite, kMemoryWrite, kReadJedecId}));
  // bflb_eflash_loader_cmd_write_memory: little endian address, then value
  auto write = std::find_if(
      chip->port.commands.begin(), chip->port.commands.end(),
      [](const SentCommand& c) { return c.id == kMemoryWrite; });
  EXPECT_EQ(write->payload,
            (Bytes{0x00, 0xF1, 0x00, 0x40, 0x45, 0x48, 0x42, 0x4E}));
  EXPECT_EQ(chip->uploaded, flash_loader(blisp_chip_bl70x));
  EXPECT_EQ(info().chip_id_size_bytes, 8);
}

TEST_F(Session, SkipsHandshakeAndUploadForRunningLoader) {
  connect(BLISP_CHIP_BL70X);
  chip->state = FakeChip::State::kLoader;
  ASSERT_EQ(blisp_session_prepare(session, nullptr), BLISP_OK);
  EXPECT_EQ(chip->command_ids(), (Bytes{kGetBootInfo, kReadJedecId}));
  EXPECT_EQ(chip->handshake_count, 0);
  EXPECT_FALSE(info().boot_rom_version_known);
  EXPECT_TRUE(has_log(BLISP_LOG_INFO, "Device already in eflash_loader."));
}

TEST_F(Session, ReportsNoChipIdForVersionOnlyBootInfo) {
  connect(BLISP_CHIP_BL70X);
  chip->state = FakeChip::State::kLoader;
  chip->on_command = [](const SentCommand& command, Bytes& reply) {
    if (command.id == kGetBootInfo) {
      reply = ok_response({0xFF, 0xFF, 0xFF, 0xFF});
    }
  };
  ASSERT_EQ(blisp_session_prepare(session, nullptr), BLISP_OK);
  EXPECT_EQ(info().chip_id_size_bytes, 0);
}

TEST_F(Session, PreparesBl808WithDetectedFlash) {
  connect(BLISP_CHIP_BL808);
  chip->jedec_reply = {0xef, 0x60, 0x18, 0x80};
  ASSERT_EQ(blisp_session_prepare(session, nullptr), BLISP_OK);
  // The BL808 sync sequence includes one memory write.
  EXPECT_EQ(chip->command_ids(),
            (Bytes{kGetBootInfo, kMemoryWrite, kGetBootInfo, kSetClock,
                   kSetFlashPara, kReadJedecId, kSetFlashPara}));
  EXPECT_EQ(info().capacity_bytes, 16u * 1024 * 1024);
  EXPECT_EQ(info().chip_id_size_bytes, 6);
  // sf_pin_cfg is bits 18:14 of the 0x01809227 in the boot info.
  EXPECT_TRUE(has_log(BLISP_LOG_INFO,
                      "Flash pin setting: 0x02, JEDEC ID: ef6018, capacity: "
                      "16384 KiB"));
}

TEST_F(Session, SkipsHandshakeForSyncedBl808) {
  connect(BLISP_CHIP_BL808);
  chip->jedec_reply = {0xef, 0x60, 0x18, 0x80};
  chip->state = FakeChip::State::kRom;
  ASSERT_EQ(blisp_session_prepare(session, nullptr), BLISP_OK);
  EXPECT_EQ(chip->command_ids(), (Bytes{kGetBootInfo, kSetClock, kSetFlashPara,
                                        kReadJedecId, kSetFlashPara}));
  EXPECT_EQ(chip->handshake_count, 0);
}

TEST_F(Session, FailsOnBlankJedecId) {
  for (enum blisp_chip_type type :
       {BLISP_CHIP_BL60X, BLISP_CHIP_BL70X, BLISP_CHIP_BL808}) {
    SCOPED_TRACE(type);
    connect(type);
    chip->jedec_reply = {0xFF, 0xFF, 0xFF, 0x80};
    EXPECT_EQ(blisp_session_prepare(session, nullptr),
              BLISP_ERR_DEVICE_NOT_FOUND);
    EXPECT_EQ(blisp_session_erase_chip(session), BLISP_ERR_INVALID_COMMAND);
    EXPECT_EQ(chip->count(kChipErase), 0u);
    close_connection();
  }
}

TEST_F(Session, AcceptsUnknownCapacity) {
  connect(BLISP_CHIP_BL70X);
  chip->jedec_reply = {0xc2, 0x20, 0x01, 0x80};
  ASSERT_EQ(blisp_session_prepare(session, nullptr), BLISP_OK);
  EXPECT_TRUE(info().jedec_id_known);
  EXPECT_EQ(info().capacity_bytes, 0u);
}

TEST_F(Session, UnknownBl808FlashNeedsPermission) {
  connect(BLISP_CHIP_BL808);
  chip->jedec_reply = {0x12, 0x34, 0x17, 0x80};
  EXPECT_EQ(blisp_session_prepare(session, nullptr), BLISP_ERR_FLASH_CONFIG);
  struct blisp_flash_options options = {};
  options.allow_default = true;
  EXPECT_EQ(blisp_session_prepare(session, &options), BLISP_OK);
}

TEST_F(Session, SendsSuppliedFlashConfig) {
  connect(BLISP_CHIP_BL808);
  struct bl808_spi_flash_cfg_t config = {};
  config.mid = 0xef;
  config.sectorSize = 8;
  config.pageSize = 256;
  struct blisp_flash_options options = {};
  options.config_name = "flash.conf";
  options.config_data = reinterpret_cast<const uint8_t*>(&config);
  options.config_size_bytes = sizeof(config);
  ASSERT_EQ(blisp_session_prepare(session, &options), BLISP_OK);
  EXPECT_EQ(parsed_config_name, "flash.conf");
  EXPECT_TRUE(has_log(BLISP_LOG_INFO, "Using flash config file flash.conf"));
  const Bytes& sent = chip->port.commands.back().payload;
  ASSERT_EQ(sent.size(), 4 + sizeof(config));
  EXPECT_EQ(memcmp(&sent[4], &config, sizeof(config)), 0);
  EXPECT_EQ(info().sector_size_bytes, 8192u);
}

TEST_F(Session, RejectsBadFlashOptionsBeforeUsingThePort) {
  const uint8_t data[] = {0};
  struct blisp_flash_options with_config = {};
  with_config.config_name = "flash.conf";
  with_config.config_data = data;
  with_config.config_size_bytes = sizeof(data);
  struct blisp_flash_options with_default = {};
  with_default.allow_default = true;
  struct blisp_flash_options with_both = with_config;
  with_both.allow_default = true;
  struct blisp_flash_options without_data = with_config;
  without_data.config_data = nullptr;

  connect(BLISP_CHIP_BL808);
  EXPECT_EQ(blisp_session_prepare(session, &with_both), BLISP_ERR_FLASH_CONFIG);
  EXPECT_EQ(blisp_session_prepare(session, &without_data),
            BLISP_ERR_INVALID_COMMAND);
  config_parse_result = BLISP_ERR_INVALID_FILE;
  EXPECT_EQ(blisp_session_prepare(session, &with_config),
            BLISP_ERR_INVALID_FILE);
  config_parse_result = BLISP_OK;
  EXPECT_TRUE(chip->port.commands.empty());
  blisp_session_close(session);
  session = nullptr;

  connect(BLISP_CHIP_BL70X);
  EXPECT_EQ(blisp_session_prepare(session, &with_default),
            BLISP_ERR_FLASH_CONFIG);
  EXPECT_EQ(blisp_session_prepare(session, &with_config),
            BLISP_ERR_INVALID_CHIP_TYPE);
  EXPECT_TRUE(chip->port.commands.empty());
}

TEST_F(Session, FailsWhenTheLoaderCannotBeAllocated) {
  connect(BLISP_CHIP_BL70X);
  auto original = blisp_chip_bl70x.load_eflash_loader;
  blisp_chip_bl70x.load_eflash_loader = [](uint8_t, uint8_t**) {
    return int64_t{BLISP_ERR_OUT_OF_MEMORY};
  };
  EXPECT_EQ(blisp_session_prepare(session, nullptr), BLISP_ERR_OUT_OF_MEMORY);
  blisp_chip_bl70x.load_eflash_loader = original;
  EXPECT_EQ(chip->count(kLoadBootHeader), 0u);
}

TEST_F(Session, OperationsNeedPreparation) {
  connect(BLISP_CHIP_BL70X);
  struct blisp_session_info result;
  struct blisp_firmware firmware = {};
  EXPECT_EQ(blisp_session_get_info(session, &result),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(read(0, 1), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(write(0, {1}), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_write_firmware(session, &firmware, &verified),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_erase_range(session, 0, 1),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_erase_chip(session), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_reset(session), BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(chip->port.commands.empty());
}

TEST_F(Session, NullArgumentsAreErrors) {
  struct blisp_session_info result;
  struct blisp_firmware firmware = {};
  const uint8_t data[] = {0};
  EXPECT_EQ(blisp_session_prepare(nullptr, nullptr), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_get_info(nullptr, &result),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_erase_chip(nullptr), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_erase_range(nullptr, 0, 1),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_reset(nullptr), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_get_error_code(nullptr), 0);
  blisp_session_close(nullptr);

  connect_and_prepare(BLISP_CHIP_BL70X);
  EXPECT_EQ(blisp_session_get_info(session, nullptr),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_read(session, 0, 1, nullptr, nullptr, &verified),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_read(session, 0, 1, store_data, this, nullptr),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_write(session, 0, nullptr, 1, &verified),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_write(session, 0, data, 1, nullptr),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_write_firmware(session, nullptr, &verified),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_write_firmware(session, &firmware, nullptr),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(chip->port.commands.empty());
}

TEST_F(Session, ReadsAndReportsVerification) {
  for (enum blisp_chip_type type : {BLISP_CHIP_BL808, BLISP_CHIP_BL70X}) {
    SCOPED_TRACE(type);
    connect_and_prepare(type);
    Bytes contents = test_data(kBlockSize + 10);
    std::copy(contents.begin(), contents.end(), chip->flash.begin() + 0x100);
    block_sizes.clear();
    received.clear();
    verified = type != BLISP_CHIP_BL808;
    ASSERT_EQ(read(0x100, kBlockSize + 10), BLISP_OK);
    EXPECT_EQ(verified, type == BLISP_CHIP_BL808);
    EXPECT_EQ(block_sizes, (std::vector<uint32_t>{kBlockSize, 10}));
    EXPECT_EQ(received, contents);
    EXPECT_EQ(progress.front(), Progress(BLISP_STAGE_READ, 0, kBlockSize + 10));
    EXPECT_EQ(progress.back(), Progress(BLISP_STAGE_READ, kBlockSize + 10,
                                        kBlockSize + 10));
    close_connection();
  }
}

TEST_F(Session, StopsReadingWhenDataIsRefused) {
  connect_and_prepare(BLISP_CHIP_BL70X);
  accept_data = false;
  EXPECT_EQ(read(0, 2 * kBlockSize), BLISP_EASY_ERR_TRANSPORT_ERROR);
  EXPECT_EQ(block_sizes.size(), 1u);
  EXPECT_FALSE(verified);
}

TEST_F(Session, WritesAndVerifiesOnBl808) {
  connect_and_prepare(BLISP_CHIP_BL808);
  Bytes data = test_data(kBlockSize + 10);
  ASSERT_EQ(write(0, data), BLISP_OK);
  EXPECT_TRUE(verified);
  EXPECT_TRUE(std::equal(data.begin(), data.end(), chip->flash.begin()));
  const uint32_t total = kBlockSize + 10;
  EXPECT_EQ(progress,
            (std::vector<Progress>{{BLISP_STAGE_ERASE, 0, 0},
                                   {BLISP_STAGE_WRITE, 0, total},
                                   {BLISP_STAGE_ERASE, 0, 0},
                                   {BLISP_STAGE_WRITE, kBlockSize, total},
                                   {BLISP_STAGE_WRITE, total, total}}));
}

TEST_F(Session, WritesWithoutVerificationOnBl70x) {
  connect_and_prepare(BLISP_CHIP_BL70X);
  Bytes data = test_data(5000);
  verified = true;
  ASSERT_EQ(write(0x2000, data), BLISP_OK);
  EXPECT_FALSE(verified);
  EXPECT_TRUE(
      std::equal(data.begin(), data.end(), chip->flash.begin() + 0x2000));
  EXPECT_EQ(chip->port.commands.back().id, kFlashWriteCheck);
  EXPECT_EQ(progress.front(), Progress(BLISP_STAGE_ERASE, 0, 0));
  EXPECT_EQ(progress.at(1), Progress(BLISP_STAGE_WRITE, 0, 5000));
  EXPECT_EQ(progress.back(), Progress(BLISP_STAGE_WRITE, 5000, 5000));
}

static struct blisp_firmware make_firmware(enum blisp_chip_type type,
                                           uint32_t header_size,
                                           uint32_t payload_address,
                                           uint32_t payload_size) {
  struct blisp_firmware firmware = {};
  firmware.chip = type;
  firmware.layout.header = {0, header_size};
  firmware.layout.payload = {payload_address, payload_size};
  firmware.header = Bytes(header_size, 0x5A);
  firmware.payload = test_data(payload_size);
  return firmware;
}

TEST_F(Session, WritesFirmwareHeaderThenPayload) {
  connect_and_prepare(BLISP_CHIP_BL70X);
  struct blisp_firmware firmware =
      make_firmware(BLISP_CHIP_BL70X, 176, 0x2000, 3000);
  ASSERT_EQ(blisp_session_write_firmware(session, &firmware, &verified),
            BLISP_OK);
  EXPECT_FALSE(verified);
  EXPECT_EQ(chip->erased, (std::vector<std::pair<uint32_t, uint32_t>>{
                              {0, 175}, {0x2000, 0x2000 + 2999}}));
  EXPECT_EQ(Bytes(chip->flash.begin(), chip->flash.begin() + 176),
            firmware.header);
  EXPECT_TRUE(std::equal(firmware.payload.begin(), firmware.payload.end(),
                         chip->flash.begin() + 0x2000));
  auto first_write = std::find(progress.begin(), progress.end(),
                               Progress(BLISP_STAGE_WRITE, 0, 3000));
  EXPECT_EQ(std::find(progress.begin(), first_write,
                      Progress(BLISP_STAGE_BOOT_HEADER, 176, 176)) !=
                first_write,
            true);
  EXPECT_TRUE(has_log(BLISP_LOG_INFO,
                      "Flashing the boot header, 176 bytes @ 0x00000000..."));
  EXPECT_TRUE(has_log(BLISP_LOG_INFO,
                      "Flashing the firmware, 3000 bytes @ 0x00002000..."));
}

TEST_F(Session, WritesFirmwareWithItsOwnHeader) {
  connect_and_prepare(BLISP_CHIP_BL808);
  struct blisp_firmware firmware =
      make_firmware(BLISP_CHIP_BL808, 0, 0, 3000);
  ASSERT_EQ(blisp_session_write_firmware(session, &firmware, &verified),
            BLISP_OK);
  EXPECT_TRUE(verified);
  EXPECT_EQ(chip->erased.size(), 1u);
}

TEST_F(Session, RejectsUnsuitableFirmwareBeforeErasing) {
  connect_and_prepare(BLISP_CHIP_BL70X);
  auto write_firmware = [this](const struct blisp_firmware& firmware) {
    return blisp_session_write_firmware(session, &firmware, &verified);
  };
  EXPECT_EQ(write_firmware(make_firmware(BLISP_CHIP_BL60X, 176, 0x2000, 1)),
            BLISP_ERR_INVALID_CHIP_TYPE);
  EXPECT_EQ(write_firmware(make_firmware(BLISP_CHIP_BL70X, 176,
                                         kFlashSize - 1, 2)),
            BLISP_ERR_INVALID_COMMAND);
  struct blisp_firmware header_outside =
      make_firmware(BLISP_CHIP_BL70X, 176, 0x2000, 1);
  header_outside.layout.header.address = kFlashSize;
  EXPECT_EQ(write_firmware(header_outside), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(write_firmware(make_firmware(BLISP_CHIP_BL70X, 176,
                                         kSectorSize - 1, 2)),
            BLISP_ERR_FLASH_CONFIG);
  struct blisp_firmware without_payload =
      make_firmware(BLISP_CHIP_BL70X, 176, 0x2000, 1);
  without_payload.payload.clear();
  EXPECT_EQ(write_firmware(without_payload), BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(chip->port.commands.empty());

  EXPECT_EQ(
      write_firmware(make_firmware(BLISP_CHIP_BL70X, 176, kSectorSize, 1)),
      BLISP_OK);
}

TEST_F(Session, EraseEndAddressIsInclusive) {
  connect_and_prepare(BLISP_CHIP_BL70X);
  ASSERT_EQ(blisp_session_erase_range(session, 0x1000, 0x2000), BLISP_OK);
  EXPECT_EQ(blisp_session_erase_range(session, kFlashSize - 1, 1), BLISP_OK);
  EXPECT_EQ(chip->erased,
            (std::vector<std::pair<uint32_t, uint32_t>>{
                {0x1000, 0x2FFF}, {kFlashSize - 1, kFlashSize - 1}}));
  // bflb_eflash_loader_cmd_erase_flash: little endian start and end address
  EXPECT_EQ(chip->port.commands.at(0).payload,
            (Bytes{0x00, 0x10, 0x00, 0x00, 0xFF, 0x2F, 0x00, 0x00}));
  EXPECT_EQ(progress.at(0), Progress(BLISP_STAGE_ERASE, 0, 0));
}

TEST_F(Session, ErasesUpToTheTopOfTheAddressSpace) {
  connect(BLISP_CHIP_BL70X);
  chip->jedec_reply = {0xc2, 0x20, 0x01, 0x80};  // Unknown capacity
  ASSERT_EQ(blisp_session_prepare(session, nullptr), BLISP_OK);
  EXPECT_EQ(blisp_session_erase_range(session, 0xFFFFF000, 0x1000), BLISP_OK);
  EXPECT_EQ(blisp_session_erase_range(session, 1, 0xFFFFFFFF), BLISP_OK);
  EXPECT_EQ(chip->erased, (std::vector<std::pair<uint32_t, uint32_t>>{
                              {0xFFFFF000, 0xFFFFFFFF}, {1, 0xFFFFFFFF}}));
  EXPECT_EQ(blisp_session_erase_range(session, 0xFFFFF000, 0x1001),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_session_erase_range(session, 0, 0),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(chip->erased.size(), 2u);
}

TEST_F(Session, ErasesTheChip) {
  connect_and_prepare(BLISP_CHIP_BL60X);
  ASSERT_EQ(blisp_session_erase_chip(session), BLISP_OK);
  EXPECT_EQ(chip->command_ids(), Bytes{kChipErase});
  EXPECT_EQ(progress, (std::vector<Progress>{{BLISP_STAGE_ERASE, 0, 0}}));
  EXPECT_TRUE(has_log(BLISP_LOG_INFO, "Erase complete!"));
}

TEST_F(Session, EraseGivesUpOnEndlessPendingReplies) {
  connect_and_prepare(BLISP_CHIP_BL70X);
  chip->port.on_command = nullptr;
  chip->port.on_starved_read = [] {
    fake_time_ms += 500;
    return Bytes{'P', 'D'};
  };
  EXPECT_EQ(blisp_session_erase_range(session, 0, kSectorSize),
            BLISP_ERR_TIMEOUT);
}

TEST_F(Session, ResetEndsThePreparedState) {
  connect_and_prepare(BLISP_CHIP_BL60X);
  EXPECT_EQ(blisp_session_reset(session), BLISP_OK);
  EXPECT_EQ(chip->command_ids(), Bytes{kReset});
  EXPECT_EQ(blisp_session_reset(session), BLISP_ERR_INVALID_COMMAND);
}

TEST_F(Session, ReportsAndClearsTheChipErrorCode) {
  connect_and_prepare(BLISP_CHIP_BL70X);
  EXPECT_EQ(blisp_session_get_error_code(session), 0);
  chip->on_command = [](const SentCommand&, Bytes& reply) {
    reply = fail_response(kChipError);
  };
  EXPECT_EQ(blisp_session_erase_chip(session), BLISP_ERR_CHIP_ERR);
  EXPECT_EQ(blisp_session_get_error_code(session), kChipError);
  chip->on_command = nullptr;
  EXPECT_EQ(blisp_session_erase_chip(session), BLISP_OK);
  EXPECT_EQ(blisp_session_get_error_code(session), 0);
}

TEST_F(Session, IgnoresTheErrorCodeOfTheFirstProbe) {
  connect(BLISP_CHIP_BL70X);
  chip->on_command = [this](const SentCommand& command, Bytes& reply) {
    if (command.id == kGetBootInfo && chip->handshake_count == 0) {
      reply = fail_response(kChipError);
    }
  };
  ASSERT_EQ(blisp_session_prepare(session, nullptr), BLISP_OK);
  EXPECT_EQ(blisp_session_get_error_code(session), 0);
}

TEST_F(Session, RestoresOuterCallbacks) {
  struct blisp_callbacks outer = {};
  blisp_context_swap(&outer);
  connect_and_prepare(BLISP_CHIP_BL70X);
  EXPECT_EQ(read(0, 1), BLISP_OK);
  EXPECT_EQ(read(kFlashSize, 1), BLISP_ERR_INVALID_COMMAND);
  is_cancelled = true;
  EXPECT_EQ(read(0, 1), BLISP_ERR_CANCELLED);
  blisp_session_close(session);
  session = nullptr;
  EXPECT_EQ(blisp_context_swap(nullptr), &outer);
}

struct PrepareStep {
  const char* name;
  enum blisp_chip_type chip;
  uint8_t command;
  size_t index;
};

class CancelPrepare : public Session,
                      public ::testing::WithParamInterface<PrepareStep> {};

TEST_P(CancelPrepare, StopsAfterTheCurrentCommand) {
  connect(GetParam().chip);
  cancel_on(GetParam().command, GetParam().index);
  EXPECT_EQ(blisp_session_prepare(session, nullptr), BLISP_ERR_CANCELLED);
  EXPECT_EQ(chip->port.commands.back().id, GetParam().command);
  EXPECT_EQ(chip->count(GetParam().command), GetParam().index);
  EXPECT_TRUE(chip->port.rx.empty());
  is_cancelled = false;
  EXPECT_EQ(read(0, 1), BLISP_ERR_INVALID_COMMAND);
}

INSTANTIATE_TEST_SUITE_P(
    Steps,
    CancelPrepare,
    ::testing::Values(
        PrepareStep{"Probe", BLISP_CHIP_BL60X, kGetBootInfo, 1},
        PrepareStep{"BootInfo", BLISP_CHIP_BL60X, kGetBootInfo, 2},
        PrepareStep{"BootHeader", BLISP_CHIP_BL60X, kLoadBootHeader, 1},
        PrepareStep{"SegmentHeader", BLISP_CHIP_BL60X, kLoadSegmentHeader, 1},
        PrepareStep{"SegmentData", BLISP_CHIP_BL60X, kLoadSegmentData, 2},
        PrepareStep{"CheckImage", BLISP_CHIP_BL60X, kCheckImage, 1},
        PrepareStep{"RunImage", BLISP_CHIP_BL60X, kRunImage, 1},
        PrepareStep{"Clock", BLISP_CHIP_BL808, kSetClock, 1},
        PrepareStep{"JedecId", BLISP_CHIP_BL808, kReadJedecId, 1}),
    [](const ::testing::TestParamInfo<PrepareStep>& test) {
      return std::string(test.param.name);
    });

TEST_F(Session, CancelsBetweenBl808FlashPins) {
  connect(BLISP_CHIP_BL808);
  chip->jedec_reply = {0xFF, 0xFF, 0xFF, 0x80};
  cancel_on(kReadJedecId, 2);
  EXPECT_EQ(blisp_session_prepare(session, nullptr), BLISP_ERR_CANCELLED);
  EXPECT_EQ(chip->count(kSetFlashPara), 2u);
}

TEST_F(Session, CancelsBetweenHandshakeAttempts) {
  connect(BLISP_CHIP_BL60X);
  chip->ignore_handshake = true;
  chip->port.on_handshake = [this] {
    is_cancelled = chip->handshake_count == 1;
    return chip->handshake();
  };
  EXPECT_EQ(blisp_session_prepare(session, nullptr), BLISP_ERR_CANCELLED);
  EXPECT_EQ(chip->handshake_count, 2);
  EXPECT_EQ(chip->count(kGetBootInfo), 1u);
}

TEST_F(Session, CancelsReadBetweenRequests) {
  connect_and_prepare(BLISP_CHIP_BL808);
  cancel_on(kFlashRead, 3);
  EXPECT_EQ(read(0, 2 * kBlockSize), BLISP_ERR_CANCELLED);
  EXPECT_EQ(chip->command_ids(), Bytes(3, kFlashRead));
  EXPECT_TRUE(block_sizes.empty());
}

TEST_F(Session, CancelsReadBetweenBlocksOutsideXipMode) {
  connect_and_prepare(BLISP_CHIP_BL808);
  cancel_on(kXipReadSha, 1);
  EXPECT_EQ(read(0, 2 * kBlockSize), BLISP_ERR_CANCELLED);
  EXPECT_EQ(chip->port.commands.back().id, kXipReadFinish);
  EXPECT_EQ(chip->count(kXipReadStart), 1u);
  EXPECT_EQ(block_sizes, std::vector<uint32_t>{kBlockSize});
}

TEST_F(Session, CancelsWriteBetweenChunks) {
  for (enum blisp_chip_type type : {BLISP_CHIP_BL808, BLISP_CHIP_BL70X}) {
    SCOPED_TRACE(type);
    connect_and_prepare(type);
    cancel_on(kFlashWrite, 2);
    EXPECT_EQ(write(0, test_data(kBlockSize)), BLISP_ERR_CANCELLED);
    EXPECT_EQ(chip->command_ids(),
              (Bytes{kFlashErase, kFlashWrite, kFlashWrite}));
    is_cancelled = false;
    close_connection();
  }
}

TEST_F(Session, CancelsWriteAfterTheRunningErase) {
  connect_and_prepare(BLISP_CHIP_BL70X);
  cancel_on(kFlashErase, 1);
  EXPECT_EQ(write(0, test_data(100)), BLISP_ERR_CANCELLED);
  EXPECT_EQ(chip->command_ids(), Bytes{kFlashErase});
  EXPECT_TRUE(chip->port.rx.empty());
}

TEST_F(Session, DoesNotRetryOrRecoverOnceCancelled) {
  connect_and_prepare(BLISP_CHIP_BL808);
  const int handshakes = chip->handshake_count;
  for (uint8_t id : {kFlashRead, kFlashErase, kFlashWrite}) {
    SCOPED_TRACE(static_cast<int>(id));
    chip->port.commands.clear();
    is_cancelled = false;
    cancel_on(id, 1, true);
    EXPECT_EQ(id == kFlashRead ? read(0, 100) : write(0, test_data(100)),
              BLISP_ERR_CANCELLED);
    EXPECT_EQ(chip->port.commands.back().id, id);
    EXPECT_EQ(chip->count(id), 1u);
  }
  EXPECT_EQ(chip->handshake_count, handshakes);
}

TEST_F(Session, CancelsFirmwareBetweenHeaderAndPayload) {
  connect_and_prepare(BLISP_CHIP_BL70X);
  struct blisp_firmware firmware =
      make_firmware(BLISP_CHIP_BL70X, 176, 0x2000, 3000);
  cancel_on(kFlashWriteCheck, 1);
  EXPECT_EQ(blisp_session_write_firmware(session, &firmware, &verified),
            BLISP_ERR_CANCELLED);
  EXPECT_EQ(chip->erased.size(), 1u);
}

TEST_F(Session, CancelledOperationSendsNothing) {
  connect_and_prepare(BLISP_CHIP_BL70X);
  is_cancelled = true;
  EXPECT_EQ(blisp_session_erase_chip(session), BLISP_ERR_CANCELLED);
  EXPECT_EQ(blisp_session_erase_range(session, 0, 1), BLISP_ERR_CANCELLED);
  EXPECT_EQ(blisp_session_reset(session), BLISP_ERR_CANCELLED);
  EXPECT_TRUE(chip->port.commands.empty());
}
