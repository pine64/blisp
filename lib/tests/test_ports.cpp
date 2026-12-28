// SPDX-License-Identifier: MIT
#include <gtest/gtest.h>
#include "fake_serial_port.h"

extern "C" {
#include <libserialport.h>
#include "blisp_session.h"
}

class ListPorts : public ::testing::Test {
 protected:
  void SetUp() override {
    fake_list_result = SP_OK;
    fake_listed_ports.clear();
  }

  void TearDown() override {
    blisp_free_ports(ports, count);
    EXPECT_EQ(fake_open_list_count, 0);
  }

  struct blisp_port_info* ports = nullptr;
  size_t count = 0;
};

TEST_F(ListPorts, CopiesNamesDescriptionsAndUsbIds) {
  fake_listed_ports = {
      {"/dev/ttyACM0", true, "Bouffalo CDC DEMO", true, 0xFFFF, 0xFFFF},
      {"/dev/ttyUSB1", true, "CP2102", true, 0x10C4, 0xEA60},
      {"/dev/ttyS0", false, "", false, 0, 0}};
  ASSERT_EQ(blisp_list_ports(&ports, &count), BLISP_OK);
  // The result must not refer to libserialport's list.
  fake_listed_ports.clear();

  ASSERT_EQ(count, 3u);
  EXPECT_STREQ(ports[0].name, "/dev/ttyACM0");
  EXPECT_STREQ(ports[0].description, "Bouffalo CDC DEMO");
  EXPECT_TRUE(ports[0].has_usb_ids);
  EXPECT_EQ(ports[0].usb_vendor_id, 0xFFFF);
  EXPECT_EQ(ports[0].usb_product_id, 0xFFFF);
  EXPECT_EQ(ports[1].usb_vendor_id, 0x10C4);
  EXPECT_EQ(ports[1].usb_product_id, 0xEA60);
  EXPECT_STREQ(ports[2].name, "/dev/ttyS0");
  EXPECT_EQ(ports[2].description, nullptr);
  EXPECT_FALSE(ports[2].has_usb_ids);
}

TEST_F(ListPorts, SucceedsWithoutPorts) {
  count = 7;
  EXPECT_EQ(blisp_list_ports(&ports, &count), BLISP_OK);
  EXPECT_EQ(count, 0u);
  EXPECT_EQ(ports, nullptr);
}

TEST_F(ListPorts, ReportsListingFailures) {
  fake_list_result = SP_ERR_FAIL;
  EXPECT_EQ(blisp_list_ports(&ports, &count), BLISP_ERR_API_ERROR);
  fake_list_result = SP_ERR_MEM;
  EXPECT_EQ(blisp_list_ports(&ports, &count), BLISP_ERR_OUT_OF_MEMORY);
  EXPECT_EQ(count, 0u);
}

TEST_F(ListPorts, RejectsMissingOutputs) {
  EXPECT_EQ(blisp_list_ports(nullptr, &count), BLISP_ERR_INVALID_COMMAND);
  EXPECT_EQ(blisp_list_ports(&ports, nullptr), BLISP_ERR_INVALID_COMMAND);
}
