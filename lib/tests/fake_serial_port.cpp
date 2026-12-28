// SPDX-License-Identifier: MIT
#include "fake_serial_port.h"
#include <algorithm>
#include <cstring>

extern "C" {
#include <libserialport.h>
}

static constexpr size_t kHeaderSize = 4;
// Split replies into small reads to exercise input draining.
static constexpr size_t kUsbPacketSize = 32;
static constexpr uint32_t kBaudRate = 460800;

uint64_t fake_time_ms = 0;

static FakeSerialPort& fake(struct sp_port* port) {
  return *reinterpret_cast<FakeSerialPort*>(port);
}

Bytes ok_response() {
  return {'O', 'K'};
}

Bytes ok_response(const Bytes& payload) {
  Bytes response = {'O', 'K', static_cast<uint8_t>(payload.size() & 0xFF),
                    static_cast<uint8_t>(payload.size() >> 8)};
  response.insert(response.end(), payload.begin(), payload.end());
  return response;
}

Bytes fail_response(uint16_t error_code) {
  return {'F', 'L', static_cast<uint8_t>(error_code & 0xFF),
          static_cast<uint8_t>(error_code >> 8)};
}

uint32_t read_u32(const Bytes& bytes, size_t offset) {
  return static_cast<uint32_t>(bytes.at(offset)) |
         static_cast<uint32_t>(bytes.at(offset + 1)) << 8 |
         static_cast<uint32_t>(bytes.at(offset + 2)) << 16 |
         static_cast<uint32_t>(bytes.at(offset + 3)) << 24;
}

struct blisp_device open_fake_device(FakeSerialPort& port,
                                     struct blisp_chip& chip) {
  struct blisp_device device = {};
  blisp_device_init(&device, &chip);
  device.serial_port = &port;
  device.current_baud_rate = kBaudRate;
  return device;
}

extern "C" {

uint64_t fake_monotonic_ms(void) {
  return fake_time_ms;
}

void fake_sleep_ms(int milliseconds) {
  fake_time_ms += static_cast<uint64_t>(milliseconds);
}

enum sp_return sp_blocking_write(struct sp_port* port,
                                 const void* buf,
                                 size_t count,
                                 unsigned int) {
  const uint8_t* bytes = static_cast<const uint8_t*>(buf);
  if (count >= kHeaderSize &&
      count == kHeaderSize + (bytes[2] | (bytes[3] << 8))) {
    SentCommand command = {bytes[0], bytes[1],
                           Bytes(bytes + kHeaderSize, bytes + count)};
    fake(port).commands.push_back(command);
    if (fake(port).on_command) {
      fake(port).queue(fake(port).on_command(command));
    }
  } else {
    fake(port).other_writes.emplace_back(bytes, bytes + count);
    if (count > 0 && bytes[0] == 'U' && fake(port).on_handshake) {
      fake(port).queue(fake(port).on_handshake());
    }
  }
  return static_cast<enum sp_return>(count);
}

enum sp_return sp_blocking_read(struct sp_port* port,
                                void* buf,
                                size_t count,
                                unsigned int timeout_ms) {
  FakeSerialPort& self = fake(port);
  self.read_timeouts_ms.push_back(timeout_ms);
  size_t available = std::min(count, self.rx.size());
  if (available < count) {
    fake_time_ms += timeout_ms;
  }
  std::copy_n(self.rx.begin(), available, static_cast<uint8_t*>(buf));
  self.rx.erase(self.rx.begin(), self.rx.begin() + available);
  return static_cast<enum sp_return>(available);
}

enum sp_return sp_blocking_read_next(struct sp_port* port,
                                     void* buf,
                                     size_t count,
                                     unsigned int timeout_ms) {
  size_t available = std::min(fake(port).rx.size(), kUsbPacketSize);
  return sp_blocking_read(port, buf,
                          std::min(count, std::max<size_t>(available, 1)),
                          timeout_ms);
}

enum sp_return sp_drain(struct sp_port*) {
  return SP_OK;
}

enum sp_return sp_flush(struct sp_port* port, enum sp_buffer) {
  fake(port).rx.clear();
  return SP_OK;
}

enum sp_return sp_set_rts(struct sp_port*, enum sp_rts) {
  return SP_OK;
}

enum sp_return sp_set_dtr(struct sp_port*, enum sp_dtr) {
  return SP_OK;
}

enum sp_return sp_close(struct sp_port*) {
  return SP_OK;
}

static FakeSerialPort usb_port;
static FakeSerialPort uart_port;

enum sp_return sp_get_port_by_name(const char* name, struct sp_port** port) {
  if (std::strcmp(name, "usb-isp") == 0) {
    *port = reinterpret_cast<struct sp_port*>(&usb_port);
  } else if (std::strcmp(name, "uart") == 0) {
    *port = reinterpret_cast<struct sp_port*>(&uart_port);
  } else {
    return SP_ERR_SUPP;
  }
  return SP_OK;
}

void sp_free_port(struct sp_port*) {}

enum sp_return sp_list_ports(struct sp_port***) {
  return SP_ERR_SUPP;
}

void sp_free_port_list(struct sp_port**) {}

char* sp_get_port_description(const struct sp_port*) {
  return nullptr;
}

char* sp_get_port_name(const struct sp_port*) {
  return nullptr;
}

enum sp_return sp_get_port_usb_vid_pid(const struct sp_port* port,
                                        int* vid,
                                        int* pid) {
  if (port != reinterpret_cast<const struct sp_port*>(&usb_port)) {
    return SP_ERR_SUPP;
  }
  *vid = *pid = 0xFFFF;
  return SP_OK;
}

enum sp_return sp_open(struct sp_port*, enum sp_mode) {
  return SP_OK;
}

enum sp_return sp_set_bits(struct sp_port*, int) {
  return SP_OK;
}

enum sp_return sp_set_parity(struct sp_port*, enum sp_parity) {
  return SP_OK;
}

enum sp_return sp_set_stopbits(struct sp_port*, int) {
  return SP_OK;
}

enum sp_return sp_set_flowcontrol(struct sp_port*, enum sp_flowcontrol) {
  return SP_OK;
}

enum sp_return sp_set_baudrate(struct sp_port*, int baud) {
  return baud > 0 ? SP_OK : SP_ERR_ARG;
}
}
