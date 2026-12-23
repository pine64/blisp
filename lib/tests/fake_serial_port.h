// SPDX-License-Identifier: MIT
// In-memory serial transport for ISP protocol tests.
#ifndef BLISP_FAKE_SERIAL_PORT_H
#define BLISP_FAKE_SERIAL_PORT_H

#include <cstdint>
#include <deque>
#include <functional>
#include <vector>

extern "C" {
#include "blisp.h"
#include "blisp_easy.h"
#include "blisp_protocol.h"
}

using Bytes = std::vector<uint8_t>;

struct SentCommand {
  uint8_t id;
  uint8_t checksum;
  Bytes payload;
};

// Simulated elapsed time includes sleeps and read timeouts.
extern uint64_t fake_time_ms;

struct FakeSerialPort {
  std::deque<uint8_t> rx;
  std::vector<SentCommand> commands;
  // Unframed writes, including USB reset and sync bytes.
  std::vector<Bytes> other_writes;
  std::vector<unsigned int> read_timeouts_ms;
  // Callbacks return raw response bytes, including status and length.
  std::function<Bytes(const SentCommand&)> on_command;
  std::function<Bytes()> on_handshake;

  void queue(const Bytes& bytes) { rx.insert(rx.end(), bytes.begin(), bytes.end()); }
};

// 'OK' status without a payload
Bytes ok_response();
// 'OK' status, u16 little endian length and `payload`
Bytes ok_response(const Bytes& payload);
// 'FL' status with the chip's error code
Bytes fail_response(uint16_t error_code);
// Little endian u32 at `offset` of `bytes`
uint32_t read_u32(const Bytes& bytes, size_t offset);

// Bypass port discovery and open the simulated device at the test baud rate.
struct blisp_device open_fake_device(FakeSerialPort& port,
                                     struct blisp_chip& chip);

#endif  // BLISP_FAKE_SERIAL_PORT_H
