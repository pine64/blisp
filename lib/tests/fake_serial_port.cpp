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
std::vector<FakeListedPort> fake_listed_ports;
int fake_list_result = SP_ERR_SUPP;
int fake_open_list_count = 0;

static FakeSerialPort usb_port;
static FakeSerialPort uart_port;

FakeSerialPort& fake_named_port(const std::string& name) {
  return name == "usb-isp" ? usb_port : uart_port;
}

static FakeSerialPort& fake(struct sp_port* port) {
  return *reinterpret_cast<FakeSerialPort*>(port);
}

void fake_list_usb_bootloader() {
  fake_list_result = SP_OK;
  fake_listed_ports = {{"usb-isp", false, "", true, 0xFFFF, 0xFFFF}};
}

static const FakeListedPort* find_listed(const struct sp_port* port) {
  for (const FakeListedPort& listed : fake_listed_ports) {
    if (reinterpret_cast<const struct sp_port*>(&listed) == port) {
      return &listed;
    }
  }
  return nullptr;
}

static void deliver_handshake_reply(FakeSerialPort& self) {
  self.queue(self.handshake_reply);
  self.handshake_reply.clear();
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
      fake(port).handshake_reply = fake(port).on_handshake();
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
  deliver_handshake_reply(self);
  if (self.rx.size() < count && self.on_starved_read) {
    self.queue(self.on_starved_read());
  }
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
  deliver_handshake_reply(fake(port));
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

enum sp_return sp_close(struct sp_port* port) {
  fake(port).open_count--;
  return SP_OK;
}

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

enum sp_return sp_list_ports(struct sp_port*** list) {
  if (fake_list_result != SP_OK) {
    return static_cast<enum sp_return>(fake_list_result);
  }
  size_t count = fake_listed_ports.size();
  *list = new struct sp_port*[count + 1];
  for (size_t i = 0; i < count; i++) {
    (*list)[i] = reinterpret_cast<struct sp_port*>(&fake_listed_ports[i]);
  }
  (*list)[count] = nullptr;
  fake_open_list_count++;
  return SP_OK;
}

void sp_free_port_list(struct sp_port** list) {
  delete[] list;
  fake_open_list_count--;
}

char* sp_get_port_name(const struct sp_port* port) {
  const FakeListedPort* listed = find_listed(port);
  return listed ? const_cast<char*>(listed->name.c_str()) : nullptr;
}

char* sp_get_port_description(const struct sp_port* port) {
  const FakeListedPort* listed = find_listed(port);
  return listed && listed->has_description
             ? const_cast<char*>(listed->description.c_str())
             : nullptr;
}

enum sp_return sp_get_port_usb_vid_pid(const struct sp_port* port,
                                        int* vid,
                                        int* pid) {
  if (const FakeListedPort* listed = find_listed(port)) {
    if (!listed->has_usb_ids) {
      return SP_ERR_SUPP;
    }
    *vid = listed->usb_vendor_id;
    *pid = listed->usb_product_id;
    return SP_OK;
  }
  if (port != reinterpret_cast<const struct sp_port*>(&usb_port)) {
    return SP_ERR_SUPP;
  }
  *vid = *pid = 0xFFFF;
  return SP_OK;
}

enum sp_return sp_open(struct sp_port* port, enum sp_mode) {
  fake(port).open_count++;
  fake(port).times_opened++;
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
