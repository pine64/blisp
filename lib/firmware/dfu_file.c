//
// Created by ralim on 25/09/22.
//
#include "dfu_file.h"
#include <inttypes.h>
#include <stdbool.h>
#include <stdlib.h>
#include "../blisp_context.h"
#include "blisp_util.h"
#include "parse_file.h"

#if defined(_MSC_VER)
#include <sys\types.h>
#endif

#define DFU_SUFFIX_LENGTH 16
#define LMDFU_PREFIX_LENGTH 8
#define LPCDFU_PREFIX_LENGTH 16

struct dfu_file {
  /* Pointer to file loaded into memory */
  const uint8_t* firmware;
  /* Different sizes */
  struct {
    size_t total;
    size_t firmware;
    int prefix;
    int suffix;
  } size;
  /* The suffix is intact but declares a length that cannot be right */
  bool bad_suffix_length;
  /* From prefix fields */
  uint32_t lmdfu_address;
  /* From prefix fields */
  uint32_t prefix_type;
  struct blisp_dfu_suffix suffix;
};

enum prefix_type {
  ZERO_PREFIX,
  DFUSE_PREFIX,
  LMDFU_PREFIX,
  LPCDFU_UNENCRYPTED_PREFIX
};

static struct dfu_file parse_dfu_suffix(const uint8_t* file_contents,
                                        size_t file_contents_length);

// ST UM0391: DfuSe target prefix and element header, little endian.
#define TARGET_PREFIX_BYTES 274u
#define ELEMENT_HEADER_BYTES 8u

static uint16_t read_le16(const uint8_t* data) {
  return (uint16_t)((uint16_t)data[0] | (uint16_t)data[1] << 8);
}

static uint32_t read_le32(const uint8_t* data) {
  return (uint32_t)data[0] | (uint32_t)data[1] << 8 |
         (uint32_t)data[2] << 16 | (uint32_t)data[3] << 24;
}

int blisp_dfu_parse_bytes(const uint8_t* data,
                          size_t size_bytes,
                          uint8_t** payload,
                          size_t* payload_length,
                          size_t* payload_address,
                          struct blisp_dfu_suffix* suffix) {
  if (suffix != NULL) {
    *suffix = (struct blisp_dfu_suffix){0};
  }
  *payload = NULL;
  *payload_length = 0;
  *payload_address = 0;
  struct dfu_file file = parse_dfu_suffix(data, size_bytes);
  if (file.bad_suffix_length) {
    return PARSED_ERROR_BAD_DFU_SUFFIX_LENGTH;
  }
  const uint8_t* target = file.firmware;
  size_t remaining = file.size.firmware;
  while (remaining >= TARGET_PREFIX_BYTES && memcmp(target, "Target", 6) == 0) {
    uint32_t target_size = read_le32(target + TARGET_PREFIX_BYTES - 8);
    uint32_t elements = read_le32(target + TARGET_PREFIX_BYTES - 4);
    remaining -= TARGET_PREFIX_BYTES;
    if (target_size > remaining) {
      break;
    }
    if (target[6] == 0) {
      // blisp programs a single contiguous firmware element on alternate 0.
      if (elements != 1 || target_size <= ELEMENT_HEADER_BYTES) {
        break;
      }
      const uint8_t* element = target + TARGET_PREFIX_BYTES;
      uint32_t length = read_le32(element + 4);
      if (length != target_size - ELEMENT_HEADER_BYTES) {
        break;
      }
      *payload = malloc(length);
      if (*payload == NULL) {
        return PARSED_ERROR_OUT_OF_MEMORY;
      }
      memcpy(*payload, element + ELEMENT_HEADER_BYTES, length);
      *payload_length = length;
      *payload_address = read_le32(element);
      if (suffix != NULL) {
        *suffix = file.suffix;
      }
      return 0;
    }
    target += TARGET_PREFIX_BYTES + (size_t)target_size;
    remaining -= target_size;
  }
  return PARSED_ERROR_BAD_DFU;
}

int dfu_file_parse(const char* file_path_on_disk,
                   uint8_t** payload,
                   size_t* payload_length,
                   size_t* payload_address,
                   struct blisp_dfu_suffix* suffix) {
  if (suffix != NULL) {
    *suffix = (struct blisp_dfu_suffix){0};
  }
  *payload = NULL;
  *payload_length = 0;
  uint8_t* contents = NULL;
  ssize_t size = get_file_contents(file_path_on_disk, &contents);
  if (size < 0) {
    return (int)size;
  }
  int res = blisp_dfu_parse_bytes(contents, (size_t)size, payload,
                                  payload_length, payload_address, suffix);
  if (res == PARSED_ERROR_BAD_DFU_SUFFIX_LENGTH) {
    // The CLI prints both messages on one line.
    int suffix_length = contents[size - DFU_SUFFIX_LENGTH + 11];
    blisp_log(BLISP_LOG_ERROR,
              "%s DFU suffix length %d"
              "Invalid or unsupported DFU firmware in %s",
              suffix_length < DFU_SUFFIX_LENGTH ? "Unsupported" : "Invalid",
              suffix_length, file_path_on_disk);
    res = PARSED_ERROR_BAD_DFU;
  } else if (res == PARSED_ERROR_BAD_DFU) {
    blisp_log(BLISP_LOG_ERROR, "Invalid or unsupported DFU firmware in %s",
              file_path_on_disk);
  }
  free(contents);
  return res;
}

// Returns false when the prefix is truncated or its lengths are inconsistent.
static bool probe_prefix(struct dfu_file* file) {
  const uint8_t* prefix = file->firmware;
  file->size.prefix = 0;
  if (file->size.total < LMDFU_PREFIX_LENGTH)
    return false;
  if (prefix[0] == 'D' && prefix[1] == 'f' && prefix[2] == 'u' &&
      prefix[3] == 'S' && prefix[4] == 'e') {
    // DfuSe header
    // https://sourceforge.net/p/dfu-util/dfu-util/ci/master/tree/dfuse-pack.py#l110

    if (file->size.total < 11)
      return false;
    file->size.prefix = 11;
    file->prefix_type = DFUSE_PREFIX;
    uint8_t numTargets = prefix[10];
    blisp_log(BLISP_LOG_INFO, "Number DFU Targets: %d", numTargets);
  }
  if ((prefix[0] == 0x01) && (prefix[1] == 0x00)) {
    uint32_t payload_length = read_le32(prefix + 4);
    uint32_t expected_payload_length =
        (uint32_t)file->size.total - LMDFU_PREFIX_LENGTH - file->size.suffix;
    if (payload_length != expected_payload_length)
      return false;
    file->prefix_type = LMDFU_PREFIX;
    file->size.prefix = LMDFU_PREFIX_LENGTH;
    file->lmdfu_address = 1024 * ((prefix[3] << 8) | prefix[2]);
  } else if (((prefix[0] & 0x3f) == 0x1a) && ((prefix[1] & 0x3f) == 0x3f)) {
    file->prefix_type = LPCDFU_UNENCRYPTED_PREFIX;
    file->size.prefix = LPCDFU_PREFIX_LENGTH;
  }

  if ((size_t)(file->size.prefix + file->size.suffix) > file->size.total)
    return false;
  return true;
}

static struct dfu_file parse_dfu_suffix(const uint8_t* file_contents,
                                        const size_t file_contents_length) {
  // This is nearly 1:1 based on
  // https://sourceforge.net/p/dfu-util/dfu-util/ci/master/tree/src/dfu_file.c#l368
  struct dfu_file output;
  memset(&output, 0, sizeof(output));
  output.firmware = file_contents;
  output.size.total = file_contents_length;
  /* Check for possible DFU file suffix by trying to parse one */

  const uint8_t* dfu_suffix;

  if (file_contents_length < DFU_SUFFIX_LENGTH) {
    output.size.firmware = 0;
    return output;
  }

  dfu_suffix = file_contents + file_contents_length - DFU_SUFFIX_LENGTH;

  if (dfu_suffix[10] != 'D' || dfu_suffix[9] != 'F' || dfu_suffix[8] != 'U') {
    output.size.firmware = 0;
    return output;
  }
  // The suffix ends in the CRC-32 of everything before it, without the final
  // inversion that crc32_calculate applies.
  output.suffix.dwCRC = read_le32(dfu_suffix + 12);
  if (output.suffix.dwCRC !=
      ~crc32_calculate(file_contents, file_contents_length - 4)) {
    output.size.firmware = 0;
    return output;
  }

  /* At this point we believe we have a DFU suffix
     so we require further checks to succeed */

  output.size.suffix = dfu_suffix[11];

  if (output.size.suffix < DFU_SUFFIX_LENGTH ||
      (size_t)output.size.suffix > file_contents_length) {
    output.bad_suffix_length = true;
    return output;
  }

  // USB DFU 1.1, Appendix A: the five numeric suffix fields are little endian.
  output.suffix.bcdDevice = read_le16(dfu_suffix);
  output.suffix.idProduct = read_le16(dfu_suffix + 2);
  output.suffix.idVendor = read_le16(dfu_suffix + 4);
  output.suffix.bcdDFU = read_le16(dfu_suffix + 6);

  if (!probe_prefix(&output)) {
    return output;
  }

  if (output.size.prefix) {
    const uint8_t* data = file_contents;
    if (output.prefix_type == LMDFU_PREFIX) {
      blisp_log(BLISP_LOG_INFO,
                "Possible TI Stellaris DFU prefix with "
                "the following properties");
      blisp_log(BLISP_LOG_INFO, "Address:        0x%08" PRIx32,
                output.lmdfu_address);
      blisp_log(BLISP_LOG_INFO, "Payload length: %" PRIu32,
                read_le32(data + 4));
    } else if (output.prefix_type == LPCDFU_UNENCRYPTED_PREFIX) {
      blisp_log(BLISP_LOG_INFO,
                "Possible unencrypted NXP LPC DFU prefix with "
                "the following properties");
      blisp_log(BLISP_LOG_INFO, "Payload length: %d kiByte",
                data[2] >> 1 | (data[3] << 7));
    }
    output.firmware =
        output.firmware + output.size.prefix;  // shift past prefix
  }
  output.size.firmware =
      output.size.total - (output.size.suffix + output.size.prefix);
  return output;
}
