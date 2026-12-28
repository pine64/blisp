// SPDX-License-Identifier: MIT
#include "blisp_session.h"

blisp_return_t blisp_list_ports(struct blisp_port_info** ports, size_t* count) {
  *ports = NULL;
  *count = 0;
  return BLISP_ERR_NOT_IMPLEMENTED;
}

void blisp_free_ports(struct blisp_port_info* ports, size_t count) {
  (void)ports; (void)count;
}
