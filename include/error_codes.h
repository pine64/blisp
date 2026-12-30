#ifndef BLISP_S_RC_ERROR_CODES_H_
#define BLISP_S_RC_ERROR_CODES_H_

typedef enum {
  BLISP_OK = 0,
  // All error states must be <0.
  // Generic error return; for when we are unsure what failed
  BLISP_ERR_UNKNOWN = -1,
  // Device did not respond, if serial link, could be that its not in boot
  // loader
  BLISP_ERR_NO_RESPONSE = -2,
  // Failed to open a device, likely libusb or permissions
  BLISP_ERR_DEVICE_NOT_FOUND = -3,  // We could not find a device
  BLISP_ERR_CANT_OPEN_DEVICE =
      -4,  // Couldn't open device; could it be permissions or its in use?
  // Can't auto-find device due it doesn't have native USB
  BLISP_ERR_NO_AUTO_FIND_AVAILABLE = -5,
  BLISP_ERR_PENDING = -6,  // Internal error for device is busy and to come back
  BLISP_ERR_CHIP_ERR = -7,           // Chip returned an error to us
  BLISP_ERR_INVALID_CHIP_TYPE = -8,  // unsupported chip type provided
  BLISP_ERR_OUT_OF_MEMORY =
      -9,  // System could not allocate enough ram (highly unlikely)
  BLISP_ERR_INVALID_COMMAND = -10,  // Invalid user command provided
  BLISP_ERR_CANT_OPEN_FILE = -11,   // Cant open the firmware file to flash
  BLISP_ERR_NOT_IMPLEMENTED = -12,  // Non implemented function called
  BLISP_ERR_API_ERROR = -13,        // Errors outside our control from api's we
                              // integrate (Generally serial port/OS related)
  BLISP_ERR_VERIFY_FAILED = -14,     // Flash contents differ from the input
  BLISP_ERR_INVALID_RESPONSE = -15,  // Response was truncated or malformed
  BLISP_ERR_FLASH_CONFIG = -16,      // Unknown flash or invalid geometry
  BLISP_ERR_CANCELLED = -17,         // The is_cancelled callback returned true
  BLISP_ERR_TIMEOUT = -18,           // The operation exceeded its deadline
  BLISP_ERR_INVALID_FILE = -19,      // Malformed or unsuitable firmware image
  // Input/output transport failed, or the data callback refused a block.
  BLISP_EASY_ERR_TRANSPORT_ERROR = -100,

} blisp_return_t;

// Easy API errors.
enum blisp_easy_error { BLISP_EASY_ERR_CHECK_IMAGE_FAILED = -101 };

// Firmware file parser errors. Zero indicates success.
#define PARSED_ERROR_INVALID_FILETYPE -0x1000
#define PARSED_ERROR_CANT_OPEN_FILE -0x1001
#define PARSED_ERROR_TOO_BIG -0x1003 /* Input expands to be too big */
#define PARSED_ERROR_OUT_OF_MEMORY -0x1004
#define PARSED_ERROR_BAD_DFU -0x1002 /* DFU file provided but not valid */
// From blisp_dfu_parse_bytes only; dfu_file_parse returns PARSED_ERROR_BAD_DFU.
#define PARSED_ERROR_BAD_DFU_SUFFIX_LENGTH -0x1005

// Error codes specific to hex parsing
#define HEX_PARSE_ERROR_INVALID_FORMAT -0x2001
#define HEX_PARSE_ERROR_CHECKSUM -0x2002
#define HEX_PARSE_ERROR_UNSUPPORTED_RECORD -0x2003
#define HEX_PARSE_ERROR_TOO_LARGE -0x2004
#define HEX_PARSE_ERROR_OUT_OF_MEMORY -1

// Flash-layout planning results use their own nonnegative result type.
// These are named to match bouffalo tooling
typedef enum {
  FLASH_LAYOUT_OK = 0,
  FLASH_LAYOUT_EMPTY,
  FLASH_LAYOUT_OUT_OF_RANGE,
  FLASH_LAYOUT_HEADER_WITHOUT_CODE,
  FLASH_LAYOUT_HEADER_MISPLACED,
  FLASH_LAYOUT_HEADER_INVALID,
  FLASH_LAYOUT_HEADER_MISSING,
} flash_layout_result_t;
#endif
