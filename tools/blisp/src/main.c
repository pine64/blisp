// SPDX-License-Identifier: MIT
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "cmd.h"

static struct cmd* const cmds[] = {&cmd_write, &cmd_iot, &cmd_read};
static const size_t cmds_count = sizeof(cmds) / sizeof(cmds[0]);

static blisp_return_t print_help(void) {
  puts("Usage:");
  for (size_t i = 0; i < cmds_count; i++) {
    blisp_return_t ret = cmds[i]->args_init();
    if (ret == BLISP_OK) {
      fputs("  blisp", stdout);
      cmds[i]->args_print_syntax();
    }
    cmds[i]->args_free();
    if (ret != BLISP_OK) {
      return ret;
    }
  }
  puts("  blisp [--help] [--version]");
  return BLISP_OK;
}

static blisp_return_t dispatch(int argc, char** argv) {
  if (argc == 2 && strcmp(argv[1], "--help") == 0) {
    return print_help();
  }
  if (argc == 2 && strcmp(argv[1], "--version") == 0) {
    puts("blisp v0.0.5");
    puts("Copyright (C) 2023 Marek Kraus and PINE64 Community");
    return BLISP_OK;
  }
  if (argc < 2) {
    print_help();
    return BLISP_ERR_INVALID_COMMAND;
  }

  // Normalize only the command token; filenames and option values retain case.
  for (char* p = argv[1]; *p; ++p) {
    *p = (char)tolower((unsigned char)*p);
  }
  for (size_t i = 0; i < cmds_count; i++) {
    const struct cmd* cmd = cmds[i];
    if (strcmp(argv[1], cmd->name) != 0) {
      continue;
    }
    blisp_return_t ret = cmd->args_init();
    if (ret == BLISP_OK) {
      ret = cmd->args_parse_exec(argc, argv);
    }
    cmd->args_free();
    return ret;
  }
  fprintf(stderr, "Unknown command: %s\n", argv[1]);
  print_help();
  return BLISP_ERR_INVALID_COMMAND;
}

int main(int argc, char** argv) {
  int ret = dispatch(argc, argv);
  return ret < 0 ? -ret : ret;
}
