// SPDX-License-Identifier: MIT
// A chip in ISP mode, for tests of whole operations.
#ifndef BLISP_FAKE_CHIP_H
#define BLISP_FAKE_CHIP_H

#include <gtest/gtest.h>
#include <algorithm>
#include <cstdint>
#include <functional>
#include <utility>
#include <vector>
#include "fake_serial_port.h"

extern "C" {
#include "blisp_sha256.h"
}

// Command IDs, payloads and replies here come from the Bouffalo SDK,
// examples/boot2_isp/bflb_eflash_loader_cmds.{c,h}, not from blisp.
constexpr uint8_t kGetBootInfo = 0x10;
constexpr uint8_t kLoadBootHeader = 0x11;
constexpr uint8_t kLoadSegmentHeader = 0x17;
constexpr uint8_t kLoadSegmentData = 0x18;
constexpr uint8_t kCheckImage = 0x19;
constexpr uint8_t kRunImage = 0x1A;
constexpr uint8_t kReset = 0x21;
constexpr uint8_t kSetClock = 0x22;
constexpr uint8_t kFlashErase = 0x30;
constexpr uint8_t kFlashWrite = 0x31;
constexpr uint8_t kFlashRead = 0x32;
constexpr uint8_t kReadJedecId = 0x36;
constexpr uint8_t kFlashWriteCheck = 0x3A;
constexpr uint8_t kSetFlashPara = 0x3B;
constexpr uint8_t kChipErase = 0x3C;
constexpr uint8_t kXipReadSha = 0x3E;
constexpr uint8_t kMemoryWrite = 0x50;
constexpr uint8_t kMemoryRead = 0x51;
constexpr uint8_t kXipReadStart = 0x60;
constexpr uint8_t kXipReadFinish = 0x61;

// HBN_RSV2, from the BL808 SDK's hbn_reg.h and HBN_Set_Hand_Off_Config
constexpr uint32_t kHbnRsv2Address = 0x2000F108;
constexpr uint32_t kUartBootRequest = 0x48400000;

constexpr uint16_t kChipError = 0x0103;
constexpr uint32_t kSectorSize = 0x1000;
constexpr uint32_t kBlockSize = 0x10000;
constexpr uint32_t kFlashSize = 0x100000;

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
        if (read_u32(payload, 0) == kHbnRsv2Address) {
          hbn_rsv2 = read_u32(payload, 4);
        }
        return ok_response();
      case kMemoryRead: {
        EXPECT_EQ(read_u32(payload, 0), kHbnRsv2Address);
        EXPECT_EQ(read_u32(payload, 4), 4u);
        Bytes value(4);
        blisp_store_u32_le(value.data(), hbn_rsv2);
        return ok_response(value);
      }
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

  // The commands sent once preparation has identified the flash
  std::vector<SentCommand> operation_commands() const {
    auto last = std::find_if(port.commands.rbegin(), port.commands.rend(),
                             [](const SentCommand& c) {
                               return c.id == kReadJedecId ||
                                      c.id == kSetFlashPara;
                             });
    return {last.base(), port.commands.end()};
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
  uint32_t hbn_rsv2 = 0;
  Bytes flash = Bytes(kFlashSize, 0xC3);
  std::vector<std::pair<uint32_t, uint32_t>> erased;
  // Runs after a command takes effect and may change the flash or the reply.
  std::function<void(const SentCommand&, Bytes&)> on_command;
};

#endif  // BLISP_FAKE_CHIP_H
