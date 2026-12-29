// SPDX-License-Identifier: MIT
#ifdef _WIN32
#define _CRT_RAND_S
#elif !defined(_POSIX_C_SOURCE)
#define _POSIX_C_SOURCE 200809L
#endif

#include <argtable3.h>
#include <blisp_easy.h>
#include <blisp_session.h>
#include <errno.h>
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <fcntl.h>
#include <windows.h>
#endif

#include "../cmd.h"
#include "../common.h"

#define DEFAULT_START_ADDRESS 0
#define MAX_REPORTED_ERRORS 10

#ifdef _WIN32
#define TEMP_SUFFIX ".tmp.XXXXXXXX"
#define TEMP_ATTEMPTS 16
#else
#define TEMP_SUFFIX ".tmp.XXXXXX"
#endif

static struct arg_rex* cmd;
static struct arg_str *port_name, *chip_type;
static struct arg_int* baudrate;
static struct arg_file* flash_config;
static struct arg_lit* allow_default;
static struct arg_int* start_address;
static struct arg_int* read_length;
static struct arg_lit* reset;
static struct arg_file* output_file;
static struct arg_end* end;
static void* cmd_read_argtable[11];

#ifdef _WIN32
// Win32 reserves DOS device names even with an extension like .tmp.12345678.
static bool is_device_name(const char* name) {
  size_t length = strcspn(name, ".");
  while (length > 0 && name[length - 1] == ' ') {
    --length;
  }
  if (length == 3) {
    return _strnicmp(name, "NUL", length) == 0 ||
           _strnicmp(name, "CON", length) == 0 ||
           _strnicmp(name, "AUX", length) == 0 ||
           _strnicmp(name, "PRN", length) == 0;
  }
  if (length == 4 && name[3] >= '0' && name[3] <= '9') {
    return _strnicmp(name, "COM", 3) == 0 || _strnicmp(name, "LPT", 3) == 0;
  }
  return _stricmp(name, "CONIN$") == 0 || _stricmp(name, "CONOUT$") == 0;
}
#endif

// Never open the destination: it may be a device or a link to another backup.
static bool can_replace_output(const char* path) {
#ifdef _WIN32
  // Reject device namespaces and NTFS streams, including drive-relative paths
  // with a second colon. A stream is not a separate file we can rename.
  char full_path[MAX_PATH];
  char* name = NULL;
  DWORD size = GetFullPathNameA(path, MAX_PATH, full_path, &name);
  if (size == 0 || size >= MAX_PATH || name == NULL || is_device_name(name) ||
      strncmp(full_path, "\\\\.\\", 4) == 0 ||
      strncmp(full_path, "\\\\?\\", 4) == 0 ||
      strchr(full_path + 2, ':') != NULL) {
    fprintf(stderr, "Invalid output path \"%s\"\n", path);
    return false;
  }
  DWORD attributes = GetFileAttributesA(path);
  if (attributes == INVALID_FILE_ATTRIBUTES) {
    DWORD error = GetLastError();
    if (error == ERROR_FILE_NOT_FOUND) {
      return true;
    }
    fprintf(stderr, "Cannot inspect \"%s\": Windows error %lu\n", path, error);
    return false;
  }
  if (!(attributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY |
                      FILE_ATTRIBUTE_DEVICE))) {
    return true;
  }
#else
  struct stat info;
  if (lstat(path, &info) != 0) {
    if (errno == ENOENT) {
      return true;
    }
    fprintf(stderr, "Cannot inspect \"%s\": %s\n", path, strerror(errno));
    return false;
  }
  if (S_ISREG(info.st_mode)) {
    return true;
  }
#endif
  fprintf(stderr, "Refusing to replace non-regular output \"%s\"\n", path);
  return false;
}

static void discard_output(const char* temp) {
#ifdef _WIN32
  int result = _unlink(temp);
#else
  int result = unlink(temp);
#endif
  if (result != 0) {
    fprintf(stderr, "Failed to remove temporary file \"%s\": %s\n", temp,
            strerror(errno));
  }
}

static FILE* create_output(char* temp, const char* path) {
  size_t length = strlen(path);
  memcpy(temp, path, length);
#ifdef _WIN32
  int fd = -1;
  for (int attempt = 0; attempt < TEMP_ATTEMPTS; ++attempt) {
    unsigned int random_value;
    int error = rand_s(&random_value);
    if (error != 0) {
      errno = error;
      return NULL;
    }
    snprintf(temp + length, sizeof(TEMP_SUFFIX), ".tmp.%08X", random_value);
    fd = _open(temp, _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY,
               _S_IREAD | _S_IWRITE);
    if (fd >= 0 || errno != EEXIST) {
      break;
    }
  }
#else
  memcpy(temp + length, TEMP_SUFFIX, sizeof(TEMP_SUFFIX));
  int fd = mkstemp(temp);
#endif
  if (fd < 0) {
    return NULL;
  }
#ifdef _WIN32
  FILE* output = _fdopen(fd, "wb");
#else
  FILE* output = fdopen(fd, "wb");
#endif
  if (output == NULL) {
    int error = errno;
#ifdef _WIN32
    int result = _close(fd);
#else
    int result = close(fd);
#endif
    if (result != 0) {
      fprintf(stderr, "Failed to close \"%s\": %s\n", temp, strerror(errno));
    }
    discard_output(temp);
    errno = error;
  }
  return output;
}

static bool publish_output(const char* temp, const char* path) {
  // The destination may have changed during a long read.
  if (!can_replace_output(path)) {
    return false;
  }
#ifdef _WIN32
  if (!MoveFileExA(temp, path, MOVEFILE_REPLACE_EXISTING)) {
    fprintf(stderr, "Failed to replace \"%s\": Windows error %lu\n", path,
            GetLastError());
    return false;
  }
#else
  if (rename(temp, path) != 0) {
    fprintf(stderr, "Failed to replace \"%s\": %s\n", path, strerror(errno));
    return false;
  }
#endif
  return true;
}

static bool write_to_file(void* user_data,
                          const uint8_t* data,
                          uint32_t size_bytes) {
  return fwrite(data, 1, size_bytes, (FILE*)user_data) == size_bytes;
}

static blisp_return_t read_flash_to_file(struct blisp_session* session,
                                         const char* path,
                                         uint32_t start,
                                         uint32_t length,
                                         bool* verified) {
  if (!can_replace_output(path)) {
    return BLISP_ERR_CANT_OPEN_FILE;
  }
  char* temp = malloc(strlen(path) + sizeof(TEMP_SUFFIX));
  if (temp == NULL) {
    fprintf(stderr, "Cannot allocate temporary path for \"%s\"\n", path);
    return BLISP_ERR_OUT_OF_MEMORY;
  }
  FILE* output = create_output(temp, path);
  if (output == NULL) {
    fprintf(stderr, "Failed to create temporary output for \"%s\": %s\n", path,
            strerror(errno));
    free(temp);
    return BLISP_ERR_CANT_OPEN_FILE;
  }

  int32_t ret = blisp_session_read(session, start, length, write_to_file,
                                   output, verified);
  if (ferror(output) && ret == BLISP_OK) {
    ret = BLISP_EASY_ERR_TRANSPORT_ERROR;
  }
  // A full disk may only be reported when closing the buffered stream.
  if (fclose(output) != 0) {
    fprintf(stderr, "Failed to finish writing output file \"%s\": %s\n", path,
            strerror(errno));
    if (ret == BLISP_OK) {
      ret = BLISP_EASY_ERR_TRANSPORT_ERROR;
    }
  }

  if (ret != BLISP_OK) {
    fprintf(stderr,
            "Failed to read %" PRIu32 " bytes of flash at 0x%08" PRIX32
            " to \"%s\", ret: %" PRId32 "\n",
            length, start, path, ret);
  } else if (!publish_output(temp, path)) {
    ret = BLISP_ERR_CANT_OPEN_FILE;
  }
  if (ret != BLISP_OK) {
    discard_output(temp);
  }
  free(temp);
  return (blisp_return_t)ret;
}

static blisp_return_t blisp_read_flash(void) {
  int baud = baudrate->count == 1 ? baudrate->ival[0] : DEFAULT_BAUDRATE;
  if (baud < 0) {
    fprintf(stderr, "Baud rate cannot be negative, got %d\n", baud);
    return BLISP_ERR_INVALID_COMMAND;
  }
  int start = start_address->count == 1 ? start_address->ival[0]
                                        : DEFAULT_START_ADDRESS;
  if (start < 0) {
    fprintf(stderr, "Start address cannot be negative, got %d\n", start);
    return BLISP_ERR_INVALID_COMMAND;
  }
  int length = read_length->ival[0];
  if (length <= 0) {
    fprintf(stderr, "Length must be above 0, got %d\n", length);
    return BLISP_ERR_INVALID_COMMAND;
  }

  const struct blisp_chip* chip;
  struct blisp_session* session;
  blisp_return_t ret = blisp_common_open_session(
      port_name, chip_type, (uint32_t)baud, &chip, &session);
  if (ret != BLISP_OK) {
    return ret;
  }

  bool verified = false;
  ret =
      blisp_common_prepare_session(session, chip, flash_config, allow_default);
  if (ret != BLISP_OK) {
    fprintf(stderr, "Failed to prepare the chip for reading flash, ret: %d\n",
            ret);
    goto close_session;
  }

  ret = read_flash_to_file(session, output_file->filename[0], (uint32_t)start,
                           (uint32_t)length, &verified);
  if (ret != BLISP_OK) {
    goto close_session;
  }
  if (verified) {
    printf("Read complete, the data matches the chip's SHA-256!\n");
  } else {
    printf(
        "Read complete! The %s can't hash its flash, so the data is not "
        "verified.\n",
        chip->type_str);
  }

  if (reset->count > 0) {
    ret = blisp_session_reset(session);
  }

close_session:
  blisp_session_close(session);
  return ret;
}

static blisp_return_t cmd_read_args_init(void) {
  size_t index = 0;

  cmd_read_argtable[index++] = cmd =
      arg_rex1(NULL, NULL, "^read$", "read", ARG_REX_ICASE, NULL);
  cmd_read_argtable[index++] = chip_type =
      arg_str1("c", "chip", "<chip_type>", "Chip Type");
  cmd_read_argtable[index++] = port_name =
      arg_str0("p", "port", "<port_name>",
               "Name/Path to the Serial Port (empty for search)");
  cmd_read_argtable[index++] = baudrate =
      arg_int0("b", "baudrate", "<baud rate>",
               "Serial baud rate (default: " XSTR(
                   DEFAULT_BAUDRATE) "; 0 selects default on native USB ISP)");
  cmd_read_argtable[index++] = allow_default =
      arg_lit0(NULL, "allow-default-flash-config",
               "Allow fallback settings for unknown BL808 or BL606P flash IDs");
  cmd_read_argtable[index++] = flash_config =
      arg_file0(NULL, "flash-config", "<conf>",
                "Bouffalo flash config file, overrides the detected flash");
  cmd_read_argtable[index++] = start_address =
      arg_int0("s", "start", "<address>",
               "Flash address to start at, decimal or 0x hex (default: " XSTR(
                   DEFAULT_START_ADDRESS) ")");
  cmd_read_argtable[index++] = read_length = arg_int1(
      "l", "length", "<bytes>", "Number of bytes to read, decimal or 0x hex");
  cmd_read_argtable[index++] = reset =
      arg_lit0(NULL, "reset", "Reset chip after read");
  cmd_read_argtable[index++] = output_file =
      arg_file1(NULL, NULL, "<output>", "File to store the flash contents in");
  cmd_read_argtable[index++] = end = arg_end(MAX_REPORTED_ERRORS);

  if (arg_nullcheck(cmd_read_argtable) != 0) {
    fprintf(stderr, "insufficient memory\n");
    return BLISP_ERR_OUT_OF_MEMORY;
  }
  return BLISP_OK;
}

static void cmd_read_args_print_syntax(void) {
  arg_print_syntax(stdout, cmd_read_argtable, "\n");
}

static void cmd_read_args_print_glossary(void) {
  fputs("Usage: blisp", stdout);
  cmd_read_args_print_syntax();
  puts("Reads flash contents to a file");
  arg_print_glossary(stdout, cmd_read_argtable, "  %-25s %s\n");
}

static blisp_return_t cmd_read_parse_exec(int argc, char** argv) {
  int errors = arg_parse(argc, argv, cmd_read_argtable);
  if (errors == 0) {
    return blisp_read_flash();
  }
  if (cmd->count == 1) {
    arg_print_errors(stderr, end, "blisp read");
    cmd_read_args_print_glossary();
  }
  return BLISP_ERR_INVALID_COMMAND;
}

static void cmd_read_free(void) {
  arg_freetable(cmd_read_argtable,
                sizeof(cmd_read_argtable) / sizeof(cmd_read_argtable[0]));
}

struct cmd cmd_read = {"read", cmd_read_args_init, cmd_read_parse_exec,
                       cmd_read_args_print_syntax, cmd_read_free};
