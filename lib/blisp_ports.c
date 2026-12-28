// SPDX-License-Identifier: MIT
#include <libserialport.h>
#include <stdlib.h>
#include <string.h>
#include "blisp_session.h"
#include "blisp_util.h"

// A NULL `text` gives a NULL copy. Returns false only if out of memory.
static bool copy_text(const char* text, char** copy) {
  *copy = NULL;
  if (text == NULL) {
    return true;
  }
  size_t size_bytes = strlen(text) + 1;
  *copy = malloc(size_bytes);
  if (*copy == NULL) {
    return false;
  }
  memcpy(*copy, text, size_bytes);
  return true;
}

static bool describe_port(const struct sp_port* port,
                          struct blisp_port_info* info) {
  if (!copy_text(sp_get_port_name(port), &info->name) ||
      !copy_text(sp_get_port_description(port), &info->description)) {
    return false;
  }
  int vendor_id, product_id;
  if (sp_get_port_usb_vid_pid(port, &vendor_id, &product_id) == SP_OK) {
    info->has_usb_ids = true;
    info->usb_vendor_id = (uint16_t)vendor_id;
    info->usb_product_id = (uint16_t)product_id;
  }
  return true;
}

static blisp_return_t copy_ports(struct sp_port** port_list,
                                 struct blisp_port_info** ports,
                                 size_t* count) {
  size_t port_count = 0;
  while (port_list[port_count] != NULL) {
    port_count++;
  }
  if (port_count == 0) {
    return BLISP_OK;
  }
  struct blisp_port_info* copies = calloc(port_count, sizeof(*copies));
  if (copies == NULL) {
    return BLISP_ERR_OUT_OF_MEMORY;
  }
  for (size_t i = 0; i < port_count; i++) {
    if (!describe_port(port_list[i], &copies[i])) {
      blisp_free_ports(copies, port_count);
      return BLISP_ERR_OUT_OF_MEMORY;
    }
  }
  *ports = copies;
  *count = port_count;
  return BLISP_OK;
}

blisp_return_t blisp_list_ports(struct blisp_port_info** ports, size_t* count) {
  if (ports == NULL || count == NULL) {
    return BLISP_ERR_INVALID_COMMAND;
  }
  *ports = NULL;
  *count = 0;

  struct sp_port** port_list;
  enum sp_return result = sp_list_ports(&port_list);
  if (result != SP_OK) {
    blisp_dlog("Couldn't list ports, err: %d", result);
    return result == SP_ERR_MEM ? BLISP_ERR_OUT_OF_MEMORY : BLISP_ERR_API_ERROR;
  }
  blisp_return_t ret = copy_ports(port_list, ports, count);
  sp_free_port_list(port_list);
  return ret;
}

void blisp_free_ports(struct blisp_port_info* ports, size_t count) {
  if (ports == NULL) {
    return;
  }
  for (size_t i = 0; i < count; i++) {
    free(ports[i].name);
    free(ports[i].description);
  }
  free(ports);
}
