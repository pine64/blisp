// SPDX-License-Identifier: MIT
#include "blisp_session.h"

blisp_return_t blisp_session_open(const struct blisp_session_options* options,
                                  struct blisp_session** session) {
  (void)options;
  *session = NULL;
  return BLISP_ERR_NOT_IMPLEMENTED;
}

blisp_return_t blisp_session_prepare(
    struct blisp_session* session,
    const struct blisp_flash_options* flash_options) {
  (void)session; (void)flash_options;
  return BLISP_ERR_NOT_IMPLEMENTED;
}

blisp_return_t blisp_session_get_info(const struct blisp_session* session,
                                      struct blisp_session_info* info) {
  (void)session; (void)info;
  return BLISP_ERR_NOT_IMPLEMENTED;
}

blisp_return_t blisp_session_read(struct blisp_session* session,
                                  uint32_t address,
                                  uint32_t length_bytes,
                                  blisp_data_callback on_data,
                                  void* on_data_user_data,
                                  bool* verified) {
  (void)session; (void)address; (void)length_bytes; (void)on_data;
  (void)on_data_user_data; (void)verified;
  return BLISP_ERR_NOT_IMPLEMENTED;
}

blisp_return_t blisp_session_write(struct blisp_session* session,
                                   uint32_t address,
                                   const uint8_t* data,
                                   uint32_t length_bytes,
                                   bool* verified) {
  (void)session; (void)address; (void)data; (void)length_bytes; (void)verified;
  return BLISP_ERR_NOT_IMPLEMENTED;
}

blisp_return_t blisp_session_write_firmware(
    struct blisp_session* session,
    const struct blisp_firmware* firmware,
    bool* verified) {
  (void)session; (void)firmware; (void)verified;
  return BLISP_ERR_NOT_IMPLEMENTED;
}

blisp_return_t blisp_session_erase_range(struct blisp_session* session,
                                         uint32_t address,
                                         uint32_t length_bytes) {
  (void)session; (void)address; (void)length_bytes;
  return BLISP_ERR_NOT_IMPLEMENTED;
}

blisp_return_t blisp_session_erase_chip(struct blisp_session* session) {
  (void)session;
  return BLISP_ERR_NOT_IMPLEMENTED;
}

blisp_return_t blisp_session_reset(struct blisp_session* session) {
  (void)session;
  return BLISP_ERR_NOT_IMPLEMENTED;
}

uint16_t blisp_session_get_error_code(const struct blisp_session* session) {
  (void)session;
  return 0;
}

void blisp_session_close(struct blisp_session* session) { (void)session; }
