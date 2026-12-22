// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include "fake_serial_port.h"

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

TEST_F(BlispProtocol, ReportsSilenceAndChipErrors) {
  EXPECT_EQ(blisp_receive_response(&device, false), BLISP_ERR_NO_RESPONSE);
  port.queue(fail_response(0x0103));
  EXPECT_EQ(blisp_receive_response(&device, false), BLISP_ERR_CHIP_ERR);
  EXPECT_EQ(device.error_code, 0x0103);
}

TEST_F(BlispProtocol, EraseWaitsWhilePending) {
  port.queue({'P', 'D', 'P', 'D', 'O', 'K'});
  EXPECT_EQ(blisp_device_flash_erase(&device, 0x1000, 0x1FFF), BLISP_OK);
  ASSERT_EQ(port.commands.size(), 1u);
  EXPECT_EQ(port.commands[0].id, BLISP_CMD_FLASH_ERASE);
  EXPECT_EQ(read_u32(port.commands[0].payload, 0), 0x1000u);
  EXPECT_EQ(read_u32(port.commands[0].payload, 4), 0x1FFFu);
}
