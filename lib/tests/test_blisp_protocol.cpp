// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include <string>
#include <utility>
#include "fake_serial_port.h"

extern "C" {
#include "blisp_context.h"
}

class BlispProtocol : public ::testing::Test {
 protected:
  FakeSerialPort port;
  struct blisp_device device = open_fake_device(port, blisp_chip_bl808);
};

TEST_F(BlispProtocol, ReceivesPayload) {
  port.queue(ok_response({1, 2, 3}));
  ASSERT_EQ(blisp_receive_response(&device, true), 3);
  EXPECT_EQ(device.rx_buffer[0], 1);
  EXPECT_EQ(device.rx_buffer[2], 3);
  EXPECT_TRUE(port.rx.empty());
}

TEST_F(BlispProtocol, ReceivesLargestPayload) {
  port.queue(ok_response(Bytes(sizeof(device.rx_buffer), 0xA5)));
  EXPECT_EQ(blisp_receive_response(&device, true),
            static_cast<int>(sizeof(device.rx_buffer)));
}

TEST_F(BlispProtocol, RejectsPayloadLargerThanBuffer) {
  port.queue(ok_response(Bytes(sizeof(device.rx_buffer) + 1, 0xA5)));
  EXPECT_EQ(blisp_receive_response(&device, true), BLISP_ERR_INVALID_RESPONSE);
}

TEST_F(BlispProtocol, RejectsTruncatedPayload) {
  Bytes response = ok_response({1, 2, 3});
  response.pop_back();
  port.queue(response);
  EXPECT_EQ(blisp_receive_response(&device, true), BLISP_ERR_INVALID_RESPONSE);
}

TEST_F(BlispProtocol, RejectsMissingPayloadLength) {
  port.queue({'O', 'K', 1});
  EXPECT_EQ(blisp_receive_response(&device, true), BLISP_ERR_INVALID_RESPONSE);
}

TEST_F(BlispProtocol, ReportsSilenceAndChipErrors) {
  EXPECT_EQ(blisp_receive_response(&device, false), BLISP_ERR_NO_RESPONSE);
  port.queue(fail_response(0x0103));
  EXPECT_EQ(blisp_receive_response(&device, false), BLISP_ERR_CHIP_ERR);
  EXPECT_EQ(device.error_code, 0x0103);
}

TEST_F(BlispProtocol, PayloadTimeoutCoversWireTimeAtLowBaudRate) {
  constexpr uint32_t kSize = 4096;
  device.current_baud_rate = 9600;
  port.queue(ok_response(Bytes(kSize, 0)));
  ASSERT_EQ(blisp_receive_response(&device, true), static_cast<int>(kSize));
  // 10 bits per byte at 9600 baud
  EXPECT_GT(port.read_timeouts_ms.back(), kSize * 10 * 1000 / 9600);
}

TEST_F(BlispProtocol, NoReadWaitsForever) {
  port.on_command = [](const SentCommand&) { return ok_response(); };
  ASSERT_EQ(blisp_device_flash_erase(&device, 0, 0xFFF), BLISP_OK);
  ASSERT_EQ(blisp_device_chip_erase(&device), BLISP_OK);
  ASSERT_EQ(blisp_device_program_check(&device), BLISP_OK);
  // libserialport treats a timeout of 0 as no timeout
  for (unsigned int timeout_ms : port.read_timeouts_ms) {
    EXPECT_GT(timeout_ms, 0u);
  }
}

TEST_F(BlispProtocol, EraseWaitsWhilePending) {
  port.queue({'P', 'D', 'P', 'D', 'O', 'K'});
  EXPECT_EQ(blisp_device_flash_erase(&device, 0x1000, 0x1FFF), BLISP_OK);
  ASSERT_EQ(port.commands.size(), 1u);
  EXPECT_EQ(port.commands[0].id, BLISP_CMD_FLASH_ERASE);
  EXPECT_EQ(read_u32(port.commands[0].payload, 0), 0x1000u);
  EXPECT_EQ(read_u32(port.commands[0].payload, 4), 0x1FFFu);
}

TEST_F(BlispProtocol, EraseTimeoutFollowsSize) {
  port.on_command = [](const SentCommand&) { return ok_response(); };
  auto timeout_ms = [this](uint32_t start, uint32_t end) {
    EXPECT_EQ(blisp_device_flash_erase(&device, start, end), BLISP_OK);
    return port.read_timeouts_ms.back();
  };
  // A two-byte range can cross a sector boundary.
  EXPECT_GT(timeout_ms(0x1FFF, 0x2000), timeout_ms(0x2000, 0x2FFF));
  EXPECT_GT(timeout_ms(0x1FFF, 0x2000), 900u);
  EXPECT_LT(timeout_ms(0, 0xFFFF), 30000u);
  EXPECT_EQ(timeout_ms(0, 0xFFFFFFFF), 100000u);
}

TEST_F(BlispProtocol, WriteStopsWhenTheInputFileIsShort) {
  port.on_command = [](const SentCommand&) { return ok_response(); };
  FILE* file = tmpfile();
  ASSERT_NE(file, nullptr);
  ASSERT_EQ(fwrite("abcd", 1, 4, file), 4u);
  rewind(file);
  struct blisp_easy_transport transport =
      blisp_easy_transport_new_from_file(file);
  EXPECT_EQ(blisp_easy_flash_write(&device, &transport, 0, 5, nullptr),
            BLISP_EASY_ERR_TRANSPORT_ERROR);
  EXPECT_TRUE(port.commands.empty());
  fclose(file);
}

TEST_F(BlispProtocol, WaitsForClockSwitch) {
  port.on_command = [](const SentCommand&) { return ok_response(); };
  uint64_t start_ms = fake_time_ms;
  ASSERT_EQ(bl808_load_clock_para(&device, true, device.current_baud_rate),
            BLISP_OK);
  EXPECT_GE(fake_time_ms - start_ms, 50u);
}

class UsbHandshake : public BlispProtocol {
 protected:
  void SetUp() override {
    device = open_fake_device(port, blisp_chip_bl70x);
    device.is_usb = true;
  }

  int count_reset_messages() const {
    int count = 0;
    for (const Bytes& bytes : port.other_writes) {
      count += !bytes.empty() && bytes[0] == 'B';
    }
    return count;
  }
};

TEST_F(UsbHandshake, DoesNotSendResetToRunningLoader) {
  port.on_handshake = [] { return ok_response(); };
  EXPECT_EQ(blisp_device_handshake(&device, false), BLISP_OK);
  EXPECT_EQ(count_reset_messages(), 0);
}

TEST_F(UsbHandshake, SendsResetWhenPlainHandshakeIsIgnored) {
  port.on_handshake = [this] {
    return count_reset_messages() > 0 ? ok_response() : Bytes{};
  };
  EXPECT_EQ(blisp_device_handshake(&device, false), BLISP_OK);
  EXPECT_EQ(count_reset_messages(), 1);
}

TEST_F(UsbHandshake, NeverSendsResetToLoaderJustStarted) {
  EXPECT_EQ(blisp_device_handshake(&device, true), BLISP_ERR_NO_RESPONSE);
  EXPECT_EQ(count_reset_messages(), 0);
}

TEST_F(BlispProtocol, RecoverLeavesXipModeWithoutHandshake) {
  port.on_command = [](const SentCommand& command) {
    return command.id == BLISP_CMD_GET_BOOTINFO ? ok_response(Bytes(24, 0))
                                                : ok_response();
  };
  port.on_handshake = [] {
    ADD_FAILURE() << "Handshake while the BootROM expects a command";
    return Bytes{};
  };
  port.queue({'K'});
  EXPECT_EQ(blisp_recover(&device), BLISP_OK);
  EXPECT_EQ(port.commands.back().id, BLISP_CMD_XIP_READ_FINISH);
  EXPECT_TRUE(port.rx.empty());
}

// Seen on a BL606P over USB: the end of a flash read reply arrived in front of
// the reply to the next command.
TEST_F(BlispProtocol, RecoverDiscardsALateReplyWithoutHandshake) {
  port.on_command = [this](const SentCommand& command) {
    if (command.id != BLISP_CMD_GET_BOOTINFO) {
      return ok_response();
    }
    Bytes reply = ok_response(Bytes(24, 0));
    if (port.commands.size() == 1) {
      const std::string late = "function";
      reply.insert(reply.begin(), late.begin(), late.end());
    }
    return reply;
  };
  uint64_t start_ms = fake_time_ms;
  EXPECT_EQ(blisp_recover(&device), BLISP_OK);
  EXPECT_TRUE(port.other_writes.empty());
  EXPECT_TRUE(port.rx.empty());
  EXPECT_LT(fake_time_ms - start_ms, 1000u);
}

// SDK boot2_isp bflb_bootrom_cmd_get_bootinfo
static const Bytes kBoot2Info = {
    0x01, 0x00, 0x08, 0x08, 0x00, 0x00, 0x00, 0x00, 0x03, 0x10, 0xc1, 0x02,
    0x0d, 0xd2, 0x1d, 0xcf, 0x0e, 0xb4, 0x18, 0x00, 0x2f, 0xf4, 0xfb, 0x08};

// Seen on a BL606P: no replies for over a second, then all of them at once.
TEST_F(BlispProtocol, RecoverWaitsOutABoot2StallWithoutHandshake) {
  constexpr size_t kStalledCommands = 5;
  device.is_boot2 = true;
  Bytes held = ok_response(Bytes(256, 0xA5));  // A flash read reply
  port.on_command = [this, &held](const SentCommand& command) {
    Bytes reply = command.id == BLISP_CMD_GET_BOOTINFO ? ok_response(kBoot2Info)
                                                       : ok_response();
    if (port.commands.size() > kStalledCommands) {
      return reply;
    }
    held.insert(held.end(), reply.begin(), reply.end());
    return port.commands.size() == kStalledCommands ? held : Bytes{};
  };
  EXPECT_EQ(blisp_recover(&device), BLISP_OK);
  EXPECT_TRUE(port.other_writes.empty());
  EXPECT_TRUE(port.rx.empty());
}

TEST_F(BlispProtocol, RecoverNeverSyncsWithBoot2) {
  device.is_boot2 = true;
  EXPECT_EQ(blisp_recover(&device), BLISP_ERR_NO_RESPONSE);
  EXPECT_TRUE(port.other_writes.empty());
}

TEST_F(BlispProtocol, RecoverRepeatsHandshakeOnceBootromExpectsIt) {
  bool connected = false;
  uint64_t start_ms = fake_time_ms;
  port.on_command = [&connected](const SentCommand& command) -> Bytes {
    if (!connected) {
      return {};
    }
    return command.id == BLISP_CMD_GET_BOOTINFO ? ok_response(Bytes(24, 0))
                                                : ok_response();
  };
  port.on_handshake = [&connected, start_ms] {
    // Wait for the simulated BL808 command timeout before resync.
    EXPECT_GE(fake_time_ms - start_ms, 2000u);
    connected = true;
    return ok_response();
  };
  EXPECT_EQ(blisp_recover(&device), BLISP_OK);
  EXPECT_TRUE(connected);
}

TEST_F(BlispProtocol, RecoverReportsUnreachableChip) {
  EXPECT_EQ(blisp_recover(&device), BLISP_ERR_NO_RESPONSE);
}

TEST_F(BlispProtocol, RecoverSendsNothingToOtherChips) {
  device = open_fake_device(port, blisp_chip_bl70x);
  port.queue({'K'});
  EXPECT_EQ(blisp_recover(&device), BLISP_OK);
  EXPECT_TRUE(port.rx.empty());
  EXPECT_TRUE(port.commands.empty());
}

// Flash Cube User Guide §5, BL616 boot info. The BL616 uses bits 19:14
// for sf_pin_cfg; BL808 uses 18:14.
static const Bytes kBootInfo = {0x01, 0x00, 0x16, 0x06, 0x00, 0x00, 0x01, 0x00,
                                0x27, 0x92, 0x80, 0x01, 0x5e, 0x64, 0xde, 0x05,
                                0xb9, 0x18, 0x19, 0x00, 0x0f, 0x75, 0x80, 0x10};

TEST_F(BlispProtocol, ParsesBootInfo) {
  port.queue(ok_response(kBootInfo));
  struct blisp_boot_info info;
  ASSERT_EQ(blisp_device_get_boot_info(&device, &info), BLISP_OK);
  EXPECT_EQ(info.boot_rom_version[0], 0x01);
  EXPECT_EQ(info.chip_id[0], 0x5e);
  EXPECT_EQ(info.chip_id[5], 0x18);
  EXPECT_EQ((info.sw_usage_0 >> 14) & 0x3F, 0x02u);
}

TEST_F(BlispProtocol, RejectsShortBl808BootInfo) {
  port.queue(ok_response({1, 0, 0, 0}));
  struct blisp_boot_info info;
  EXPECT_EQ(blisp_device_get_boot_info(&device, &info),
            BLISP_ERR_INVALID_RESPONSE);
}

TEST_F(BlispProtocol, AcceptsVersionOnlyBootInfoFromOtherChips) {
  device = open_fake_device(port, blisp_chip_bl70x);
  port.queue(ok_response({0xFF, 0xFF, 0xFF, 0xFF}));
  struct blisp_boot_info info;
  ASSERT_EQ(blisp_device_get_boot_info(&device, &info), BLISP_OK);
  EXPECT_EQ(info.boot_rom_version[3], 0xFF);
  EXPECT_EQ(info.sw_usage_0, 0u);
}

TEST_F(BlispProtocol, ZeroBaudUsesNominalRateOnlyForNativeUsb) {
  EXPECT_EQ(blisp_device_open(&device, "uart", 0), BLISP_ERR_INVALID_COMMAND);
  ASSERT_EQ(blisp_device_open(&device, "usb-isp", 0), BLISP_OK);
  EXPECT_EQ(device.current_baud_rate, BLISP_DEFAULT_BAUDRATE);
  blisp_device_close(&device);
  ASSERT_EQ(blisp_device_open(&device, "uart", 1000000), BLISP_OK);
  EXPECT_EQ(device.current_baud_rate, 1000000u);
  blisp_device_close(&device);
}

TEST_F(BlispProtocol, ResetAcceptsDisconnectButReportsChipErrors) {
  device = open_fake_device(port, blisp_chip_bl70x);
  EXPECT_EQ(blisp_device_reset(&device), BLISP_OK);
  port.queue(fail_response(0x0103));
  EXPECT_EQ(blisp_device_reset(&device), BLISP_ERR_CHIP_ERR);
  EXPECT_EQ(device.error_code, 0x0103);
}

TEST_F(BlispProtocol, ChecksBootInfoAfterLastHandshake) {
  int probes = 0;
  port.on_handshake = [] { return ok_response(); };
  port.on_command = [&probes](const SentCommand& command) {
    if (command.id == BLISP_CMD_GET_BOOTINFO) {
      return ++probes == 4 ? ok_response(Bytes(24, 0)) : ok_response({1});
    }
    return ok_response();
  };
  EXPECT_EQ(blisp_recover(&device), BLISP_OK);
  EXPECT_EQ(probes, 4);
  EXPECT_EQ(port.commands.back().id, BLISP_CMD_XIP_READ_FINISH);
}

TEST_F(BlispProtocol, RejectsTruncatedRecoveryProbe) {
  port.on_handshake = [] { return ok_response(); };
  port.on_command = [](const SentCommand&) { return ok_response({1}); };
  EXPECT_EQ(blisp_recover(&device), BLISP_ERR_INVALID_RESPONSE);
}

TEST_F(BlispProtocol, RequiresConfirmedXipExitForRecovery) {
  port.on_command = [](const SentCommand& command) {
    return command.id == BLISP_CMD_GET_BOOTINFO ? ok_response(Bytes(24, 0))
                                                : fail_response(0x0103);
  };
  EXPECT_EQ(blisp_recover(&device), BLISP_ERR_CHIP_ERR);
  EXPECT_EQ(device.error_code, 0x0103);
}

TEST_F(BlispProtocol, BoundsWriteFramesBeforeCopying) {
  Bytes data(sizeof(device.tx_buffer) - 8, 0xa5);
  EXPECT_EQ(blisp_device_flash_write(&device, 0, data.data(), data.size() + 1),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_device_flash_write(&device, 0, data.data(), UINT32_MAX),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_send_command(&device, 0x31, data.data(), UINT16_MAX, true),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_TRUE(port.commands.empty());
  port.queue(ok_response());
  ASSERT_EQ(blisp_device_flash_write(&device, 0x1234, data.data(), data.size()),
            BLISP_OK);
  const auto& frame = port.commands.back();
  EXPECT_EQ(read_u32(frame.payload, 0), 0x1234u);
  EXPECT_EQ(Bytes(frame.payload.begin() + 4, frame.payload.end()), data);
}

TEST_F(BlispProtocol, EnforcesPinecilLoaderCapacity) {
  device = open_fake_device(port, blisp_chip_bl70x);
  // JEDEC response captured from the Pinecil V2 loader, Macronix 8 Mbit.
  port.queue(ok_response({0xc2, 0x20, 0x14, 0x80}));
  uint8_t id[BLISP_JEDEC_ID_SIZE];
  ASSERT_EQ(blisp_device_read_jedec_id(&device, id), BLISP_OK);
  EXPECT_EQ(device.flash_limit_bytes, 0x100000u);
  uint8_t data[2] = {};
  uint32_t received;
  EXPECT_EQ(blisp_device_flash_read(&device, 0xfffff, data, 2, &received),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_device_flash_write(&device, 0xfffff, data, 2),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_device_flash_erase(&device, 0xfffff, 0x100000),
            BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_device_flash_erase(&device, 5, 4), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(port.commands.size(), 1u);
  port.queue(ok_response({0x12, 0x34}));
  EXPECT_EQ(blisp_device_flash_read(&device, 0xffffe, data, 2, &received),
            BLISP_OK);
  EXPECT_EQ(received, 2u);
}

// One 'PD' (busy) reply per half second
static void reply_pending_forever(FakeSerialPort& port) {
  port.on_starved_read = [] {
    fake_time_ms += 500;
    return Bytes{'P', 'D'};
  };
}

TEST_F(BlispProtocol, EndlessPendingRepliesDoNotExtendRangeErase) {
  for (struct blisp_chip* chip : {&blisp_chip_bl70x, &blisp_chip_bl808}) {
    SCOPED_TRACE(chip->type_str);
    device = open_fake_device(port, *chip);
    reply_pending_forever(port);
    uint64_t start_ms = fake_time_ms;
    EXPECT_EQ(blisp_device_flash_erase(&device, 0, 0xFFFF), BLISP_ERR_TIMEOUT);
    // SDK bflb_sflash.c allows 1.5 times the configured erase time. In
    // bflb_sf_cfg.c the longest is 6 s, for time_e_sector.
    EXPECT_GT(fake_time_ms - start_ms, 9000u);
    EXPECT_LT(fake_time_ms - start_ms, 60u * 1000);
  }
}

TEST_F(BlispProtocol, EndlessPendingRepliesDoNotExtendChipErase) {
  device = open_fake_device(port, blisp_chip_bl70x);
  reply_pending_forever(port);
  uint64_t start_ms = fake_time_ms;
  EXPECT_EQ(blisp_device_chip_erase(&device), BLISP_ERR_TIMEOUT);
  // The largest SDK bflb_sf_cfg.c time_ce is 65 s, polled for 1.5 times that.
  EXPECT_GT(fake_time_ms - start_ms, 97500u);
  EXPECT_LT(fake_time_ms - start_ms, 300u * 1000);
}

TEST_F(BlispProtocol, TimedOutEraseIsNotRepeated) {
  reply_pending_forever(port);
  Bytes data(16, 0);
  EXPECT_EQ(blisp_easy_flash_program(&device, data.data(), 0, 16, nullptr),
            BLISP_ERR_TIMEOUT);
  EXPECT_EQ(port.commands.size(), 1u);
}

TEST_F(BlispProtocol, DiscardStopsWhenInputTricklesIn) {
  port.on_starved_read = [] {
    fake_time_ms += 40;
    return Bytes{'x'};
  };
  uint64_t start_ms = fake_time_ms;
  blisp_discard_input(&device);
  // The byte limit alone would allow 65536 * 40 ms.
  EXPECT_LT(fake_time_ms - start_ms, 10u * 1000);
}

using LogLines = std::vector<std::pair<blisp_log_level_t, std::string>>;

static void record_log(void* user_data, blisp_log_level_t level,
                       const char* message) {
  static_cast<LogLines*>(user_data)->emplace_back(level, message);
}

TEST_F(BlispProtocol, HandshakeLogsWholeLines) {
  LogLines lines;
  struct blisp_callbacks callbacks = {};
  callbacks.user_data = &lines;
  callbacks.log = record_log;
  port.on_handshake = [] { return Bytes{0x12, 0xAB}; };
  const struct blisp_callbacks* previous = blisp_context_swap(&callbacks);
  EXPECT_EQ(blisp_device_handshake(&device, true), BLISP_ERR_NO_RESPONSE);
  blisp_context_swap(previous);

  ASSERT_EQ(lines.size(), 11u);  // Two for each attempt and a summary
  EXPECT_EQ(lines[0].second,
            "Received incorrect handshake response from chip (attempt 1/5).");
  EXPECT_EQ(lines[1].second,
            "Could not find 0x4F 0x4B ('O', 'K') in: 0x12 0xAB ");
  EXPECT_EQ(lines[1].first, BLISP_LOG_WARN);
}

TEST_F(BlispProtocol, HandshakeLineFitsTheLongestReply) {
  port.on_handshake = [] { return Bytes(20, 0xFF); };
  ::testing::internal::CaptureStderr();
  EXPECT_EQ(blisp_device_handshake(&device, true), BLISP_ERR_NO_RESPONSE);
  std::string error = ::testing::internal::GetCapturedStderr();
  std::string line = "Could not find 0x4F 0x4B ('O', 'K') in: ";
  for (int i = 0; i < 20; i++) {
    line += "0xFF ";
  }
  EXPECT_NE(error.find(line + "\n"), std::string::npos) << error;
}

TEST_F(BlispProtocol, HashMismatchLogsWholeLines) {
  port.on_command = [](const SentCommand& command) {
    return command.id == BLISP_CMD_FLASH_XIP_READSHA
               ? ok_response(Bytes(BLISP_SHA256_SIZE, 0xAB))
               : ok_response();
  };
  LogLines lines;
  struct blisp_callbacks callbacks = {};
  callbacks.user_data = &lines;
  callbacks.log = record_log;
  const uint8_t data[] = {'a', 'b', 'c'};
  const struct blisp_callbacks* previous = blisp_context_swap(&callbacks);
  EXPECT_EQ(blisp_easy_flash_verify(&device, data, 0x1000, sizeof(data)),
            BLISP_ERR_VERIFY_FAILED);
  blisp_context_swap(previous);

  ASSERT_EQ(lines.size(), 3u);
  EXPECT_EQ(lines[0].second,
            "SHA-256 mismatch for 3 bytes of flash at 0x00001000");
  // SHA-256 of "abc", from the examples NIST publishes for FIPS 180-4
  EXPECT_EQ(lines[1].second,
            "  expected: ba7816bf8f01cfea414140de5dae2223"
            "b00361a396177a9cb410ff61f20015ad");
  std::string flash_line = "  flash:    ";
  for (int i = 0; i < BLISP_SHA256_SIZE; i++) {
    flash_line += "ab";
  }
  EXPECT_EQ(lines[2].second, flash_line);
}

TEST_F(BlispProtocol, CancellationInterruptsTheRecoveryWait) {
  uint64_t cancel_at_ms = fake_time_ms + 1000;
  struct blisp_callbacks callbacks = {};
  callbacks.user_data = &cancel_at_ms;
  callbacks.is_cancelled = [](void* user_data) {
    return fake_time_ms >= *static_cast<uint64_t*>(user_data);
  };
  const struct blisp_callbacks* previous = blisp_context_swap(&callbacks);
  EXPECT_EQ(blisp_recover(&device), BLISP_ERR_CANCELLED);
  blisp_context_swap(previous);
  EXPECT_LE(fake_time_ms, cancel_at_ms + 200);
  EXPECT_TRUE(port.other_writes.empty());
}

TEST_F(BlispProtocol, LoadsRamAppFromTheRestOfAFile) {
  device = open_fake_device(port, blisp_chip_bl60x);
  // SDK bflb_bootrom_cmd_load_segheader returns the 16 byte header.
  port.on_command = [](const SentCommand& command) {
    return command.id == 0x17 ? ok_response(command.payload) : ok_response();
  };
  FILE* file = tmpfile();
  ASSERT_NE(file, nullptr);
  ASSERT_EQ(fwrite("skipABCDE", 1, 9, file), 9u);
  ASSERT_EQ(fseek(file, 4, SEEK_SET), 0);
  struct blisp_easy_transport transport =
      blisp_easy_transport_new_from_file(file);
  EXPECT_EQ(blisp_easy_load_ram_app(&device, &transport, nullptr), BLISP_OK);
  fclose(file);

  ASSERT_EQ(port.commands.size(), 3u);
  EXPECT_EQ(read_u32(port.commands[1].payload, 4), 5u);
  EXPECT_EQ(port.commands[2].id, 0x18);
  EXPECT_EQ(port.commands[2].payload, (Bytes{'A', 'B', 'C', 'D', 'E'}));
}
