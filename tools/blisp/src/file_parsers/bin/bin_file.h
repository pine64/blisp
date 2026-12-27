//
// Created by ralim on 01/08/23.
//

#ifndef BLISP_BIN_FILE_H
#define BLISP_BIN_FILE_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef __cplusplus
extern "C" {
#endif

// Returns 0 on success or a negative parser error. The caller frees *payload,
// which is NULL on error or for an empty file.
int bin_file_parse(const char* file_path_on_disk,
                   uint8_t** payload,
                   size_t* payload_length,
                   size_t* payload_address);
#ifdef __cplusplus
};
#endif

#endif  // BLISP_BIN_FILE_H
