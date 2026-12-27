#include <errno.h>
#include <stdint.h>
#include <string.h>
#include "parse_file.h"

ssize_t get_file_contents_bounded(const char* path,
                                  uint8_t** file_contents,
                                  size_t max_bytes) {
  if (file_contents == NULL) {
    return PARSED_ERROR_CANT_OPEN_FILE;
  }
  *file_contents = NULL;
  if (path == NULL || *path == '\0') {
    fprintf(stderr, "Missing input file path.\n");
    return PARSED_ERROR_CANT_OPEN_FILE;
  }

  FILE* file = fopen(path, "rb");
  if (file == NULL) {
    fprintf(stderr, "Cannot open \"%s\": %s\n", path, strerror(errno));
    return PARSED_ERROR_CANT_OPEN_FILE;
  }

  ssize_t result = PARSED_ERROR_CANT_OPEN_FILE;
  uint8_t* buffer = NULL;
  long length;
  if (fseek(file, 0, SEEK_END) != 0 || (length = ftell(file)) < 0 ||
      fseek(file, 0, SEEK_SET) != 0) {
    fprintf(stderr, "Cannot determine size of \"%s\": %s\n", path,
            strerror(errno));
    goto done;
  }
  // The returned byte count must also fit the signed result type.
  if (max_bytes > SIZE_MAX / 2) {
    max_bytes = SIZE_MAX / 2;
  }
  if ((uintmax_t)length > max_bytes) {
    fprintf(stderr, "File \"%s\" is %ld bytes; maximum is %zu bytes.\n", path,
            length, max_bytes);
    result = PARSED_ERROR_TOO_BIG;
    goto done;
  }
  if (length > 0) {
    buffer = malloc((size_t)length);
    if (buffer == NULL) {
      fprintf(stderr, "Cannot allocate %ld bytes for \"%s\".\n", length, path);
      result = PARSED_ERROR_OUT_OF_MEMORY;
      goto done;
    }
    size_t count = fread(buffer, 1, (size_t)length, file);
    if (count != (size_t)length) {
      fprintf(stderr, "Read %zu of %ld bytes from \"%s\": %s\n", count, length,
              path, ferror(file) ? strerror(errno) : "unexpected end of file");
      goto done;
    }
  }
  result = (ssize_t)length;

done:
  if (fclose(file) != 0) {
    fprintf(stderr, "Cannot close \"%s\": %s\n", path, strerror(errno));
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
