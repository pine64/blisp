#include <errno.h>
#include <stdint.h>
#include <string.h>
#include "../blisp_context.h"
#include "parse_file.h"

#define STREAM_INITIAL_CAPACITY_BYTES 4096

ssize_t get_file_contents_bounded(const char* path,
                                  uint8_t** file_contents,
                                  size_t max_bytes) {
  if (file_contents == NULL) {
    return PARSED_ERROR_CANT_OPEN_FILE;
  }
  *file_contents = NULL;
  if (path == NULL || *path == '\0') {
    blisp_log(BLISP_LOG_ERROR, "Missing input file path.");
    return PARSED_ERROR_CANT_OPEN_FILE;
  }

  FILE* file = fopen(path, "rb");
  if (file == NULL) {
    blisp_log(BLISP_LOG_ERROR, "Cannot open \"%s\": %s", path, strerror(errno));
    return PARSED_ERROR_CANT_OPEN_FILE;
  }

  ssize_t result = PARSED_ERROR_CANT_OPEN_FILE;
  uint8_t* buffer = NULL;
  long length;
  if (fseek(file, 0, SEEK_END) != 0 || (length = ftell(file)) < 0 ||
      fseek(file, 0, SEEK_SET) != 0) {
    blisp_log(BLISP_LOG_ERROR, "Cannot determine size of \"%s\": %s", path,
              strerror(errno));
    goto done;
  }
  // The returned byte count must also fit the signed result type.
  if (max_bytes > SIZE_MAX / 2) {
    max_bytes = SIZE_MAX / 2;
  }
  if ((uintmax_t)length > max_bytes) {
    blisp_log(BLISP_LOG_ERROR,
              "File \"%s\" is %ld bytes; maximum is %zu bytes.", path, length,
              max_bytes);
    result = PARSED_ERROR_TOO_BIG;
    goto done;
  }
  if (length > 0) {
    buffer = malloc((size_t)length);
    if (buffer == NULL) {
      blisp_log(BLISP_LOG_ERROR, "Cannot allocate %ld bytes for \"%s\".",
                length, path);
      result = PARSED_ERROR_OUT_OF_MEMORY;
      goto done;
    }
    size_t count = fread(buffer, 1, (size_t)length, file);
    if (count != (size_t)length) {
      blisp_log(BLISP_LOG_ERROR, "Read %zu of %ld bytes from \"%s\": %s", count,
                length, path,
                ferror(file) ? strerror(errno) : "unexpected end of file");
      goto done;
    }
  }
  result = (ssize_t)length;

done:
  if (fclose(file) != 0) {
    blisp_log(BLISP_LOG_ERROR, "Cannot close \"%s\": %s", path,
              strerror(errno));
    result = PARSED_ERROR_CANT_OPEN_FILE;
  }
  if (result < 0) {
    free(buffer);
  } else {
    *file_contents = buffer;
  }
  return result;
}

ssize_t get_file_contents(const char* path, uint8_t** file_contents) {
  return get_file_contents_bounded(path, file_contents, SIZE_MAX);
}

int blisp_read_stream(FILE* file, uint8_t** contents, size_t* size_bytes) {
  *contents = NULL;
  *size_bytes = 0;
  size_t capacity_bytes = STREAM_INITIAL_CAPACITY_BYTES;
  size_t length_bytes = 0;
  uint8_t* buffer = malloc(capacity_bytes);
  if (buffer == NULL) {
    return PARSED_ERROR_OUT_OF_MEMORY;
  }
  for (;;) {
    length_bytes +=
        fread(buffer + length_bytes, 1, capacity_bytes - length_bytes, file);
    if (length_bytes < capacity_bytes) {
      break;
    }
    uint8_t* larger = capacity_bytes > SIZE_MAX / 2
                          ? NULL
                          : realloc(buffer, capacity_bytes * 2);
    if (larger == NULL) {
      free(buffer);
      return PARSED_ERROR_OUT_OF_MEMORY;
    }
    buffer = larger;
    capacity_bytes *= 2;
  }
  if (ferror(file)) {
    free(buffer);
    return PARSED_ERROR_CANT_OPEN_FILE;
  }
  *contents = buffer;
  *size_bytes = length_bytes;
  return 0;
}
