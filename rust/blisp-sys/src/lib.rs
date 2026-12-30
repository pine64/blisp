// SPDX-License-Identifier: MIT
//! Raw FFI for blisp. See `include/blisp_session.h` and `include/blisp_firmware.h`
//! for ownership, lengths, callback lifetimes and return codes. Serialize access:
//! the library has process-wide state. Callbacks must not unwind into C.
//!
//! C enums are passed as `c_int`, so that a value unknown to Rust is not
//! undefined behaviour.

use std::ffi::{c_char, c_int, c_void};
use std::marker::{PhantomData, PhantomPinned};

pub const OK: c_int = 0;
pub const ERR_UNKNOWN: c_int = -1;
pub const ERR_NO_RESPONSE: c_int = -2;
pub const ERR_DEVICE_NOT_FOUND: c_int = -3;
pub const ERR_CANT_OPEN_DEVICE: c_int = -4;
pub const ERR_NO_AUTO_FIND_AVAILABLE: c_int = -5;
pub const ERR_PENDING: c_int = -6;
pub const ERR_CHIP_ERR: c_int = -7;
pub const ERR_INVALID_CHIP_TYPE: c_int = -8;
pub const ERR_OUT_OF_MEMORY: c_int = -9;
pub const ERR_INVALID_COMMAND: c_int = -10;
pub const ERR_CANT_OPEN_FILE: c_int = -11;
pub const ERR_NOT_IMPLEMENTED: c_int = -12;
pub const ERR_API_ERROR: c_int = -13;
pub const ERR_VERIFY_FAILED: c_int = -14;
pub const ERR_INVALID_RESPONSE: c_int = -15;
pub const ERR_FLASH_CONFIG: c_int = -16;
pub const ERR_CANCELLED: c_int = -17;
pub const ERR_TIMEOUT: c_int = -18;
pub const ERR_INVALID_FILE: c_int = -19;
pub const EASY_ERR_TRANSPORT_ERROR: c_int = -100;
pub const EASY_ERR_CHECK_IMAGE_FAILED: c_int = -101;

pub const LOG_ERROR: c_int = 0;
pub const LOG_WARN: c_int = 1;
pub const LOG_INFO: c_int = 2;
pub const LOG_DEBUG: c_int = 3;

pub const STAGE_PREPARE: c_int = 0;
pub const STAGE_ERASE: c_int = 1;
pub const STAGE_BOOT_HEADER: c_int = 2;
pub const STAGE_WRITE: c_int = 3;
pub const STAGE_READ: c_int = 4;

pub const FIRMWARE_BIN: c_int = 0;
pub const FIRMWARE_HEX: c_int = 1;
pub const FIRMWARE_DFU: c_int = 2;

pub const CHIP_BL60X: c_int = 0;
pub const CHIP_BL70X: c_int = 1;
pub const CHIP_BL606P: c_int = 2;
pub const CHIP_BL808: c_int = 3;

/// A type that C allocates and only C can look into.
#[repr(C)]
pub struct Opaque {
    _data: [u8; 0],
    _not_send_sync_or_unpin: PhantomData<(*mut u8, PhantomPinned)>,
}

#[repr(C)]
pub struct Session(Opaque);

#[repr(C)]
pub struct Firmware(Opaque);

#[repr(C)]
pub struct Callbacks {
    pub user_data: *mut c_void,
    pub log: Option<unsafe extern "C" fn(*mut c_void, c_int, *const c_char)>,
    pub progress: Option<unsafe extern "C" fn(*mut c_void, c_int, u32, u32)>,
    pub is_cancelled: Option<unsafe extern "C" fn(*mut c_void) -> bool>,
}

pub type DataCallback = unsafe extern "C" fn(*mut c_void, *const u8, u32) -> bool;

#[repr(C)]
pub struct SessionOptions {
    pub chip: c_int,
    pub port_name: *const c_char,
    pub baud_rate: u32,
    pub callbacks: Callbacks,
}

#[repr(C)]
pub struct FlashOptions {
    pub config_name: *const c_char,
    pub config_data: *const u8,
    pub config_size_bytes: usize,
    pub allow_default: bool,
}

#[repr(C)]
#[derive(Default)]
pub struct SessionInfo {
    pub boot_rom_version: [u8; 4],
    pub boot_rom_version_known: bool,
    pub chip_id: [u8; 8],
    pub chip_id_size_bytes: u8,
    pub jedec_id: [u8; 3],
    pub jedec_id_known: bool,
    pub capacity_bytes: u32,
    pub sector_size_bytes: u32,
}

#[repr(C)]
pub struct PortInfo {
    pub name: *mut c_char,
    pub description: *mut c_char,
    pub has_usb_ids: bool,
    pub usb_vendor_id: u16,
    pub usb_product_id: u16,
}

#[repr(C)]
pub struct FlashRange {
    pub address: u32,
    pub length_bytes: u32,
}

#[repr(C)]
pub struct FirmwareLayout {
    pub header: FlashRange,
    pub payload: FlashRange,
}

unsafe extern "C" {
    pub fn blisp_session_open(options: *const SessionOptions, session: *mut *mut Session) -> c_int;
    pub fn blisp_session_prepare(
        session: *mut Session,
        flash_options: *const FlashOptions,
    ) -> c_int;
    pub fn blisp_session_get_info(session: *const Session, info: *mut SessionInfo) -> c_int;
    pub fn blisp_session_read(
        session: *mut Session,
        address: u32,
        length_bytes: u32,
        on_data: Option<DataCallback>,
        on_data_user_data: *mut c_void,
        verified: *mut bool,
    ) -> c_int;
    pub fn blisp_session_write(
        session: *mut Session,
        address: u32,
        data: *const u8,
        length_bytes: u32,
        verified: *mut bool,
    ) -> c_int;
    pub fn blisp_session_write_firmware(
        session: *mut Session,
        firmware: *const Firmware,
        verified: *mut bool,
    ) -> c_int;
    pub fn blisp_session_erase_range(
        session: *mut Session,
        address: u32,
        length_bytes: u32,
    ) -> c_int;
    pub fn blisp_session_erase_chip(session: *mut Session) -> c_int;
    pub fn blisp_session_reset(session: *mut Session) -> c_int;
    pub fn blisp_session_get_error_code(session: *const Session) -> u16;
    pub fn blisp_session_close(session: *mut Session);

    pub fn blisp_list_ports(ports: *mut *mut PortInfo, count: *mut usize) -> c_int;
    pub fn blisp_free_ports(ports: *mut PortInfo, count: usize);

    pub fn blisp_firmware_load(
        format: c_int,
        data: *const u8,
        size_bytes: usize,
        chip: c_int,
        callbacks: *const Callbacks,
        firmware: *mut *mut Firmware,
    ) -> c_int;
    pub fn blisp_firmware_place_partition(
        firmware: *mut Firmware,
        name: *const c_char,
        address: u32,
    ) -> c_int;
    pub fn blisp_firmware_get_layout(firmware: *const Firmware) -> FirmwareLayout;
    pub fn blisp_firmware_get_header(firmware: *const Firmware) -> *const u8;
    pub fn blisp_firmware_get_payload(firmware: *const Firmware) -> *const u8;
    pub fn blisp_firmware_get_chip(firmware: *const Firmware) -> c_int;
    pub fn blisp_firmware_free(firmware: *mut Firmware);

}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::{offset_of, size_of};

    // Defined in `abi_check.c`.
    unsafe extern "C" {
        safe static blisp_sys_callbacks_layout: [usize; 5];
        safe static blisp_sys_session_options_layout: [usize; 5];
        safe static blisp_sys_flash_options_layout: [usize; 5];
        safe static blisp_sys_session_info_layout: [usize; 9];
        safe static blisp_sys_port_info_layout: [usize; 6];
        safe static blisp_sys_firmware_layout_layout: [usize; 6];
        safe static blisp_sys_enum_sizes: [usize; 5];
        safe static blisp_sys_return_codes: [c_int; 22];
        safe static blisp_sys_enum_values: [c_int; 16];
    }

    #[test]
    fn struct_layouts_match_the_headers() {
        assert_eq!(
            blisp_sys_callbacks_layout,
            [
                size_of::<Callbacks>(),
                offset_of!(Callbacks, user_data),
                offset_of!(Callbacks, log),
                offset_of!(Callbacks, progress),
                offset_of!(Callbacks, is_cancelled),
            ]
        );
        assert_eq!(
            blisp_sys_session_options_layout,
            [
                size_of::<SessionOptions>(),
                offset_of!(SessionOptions, chip),
                offset_of!(SessionOptions, port_name),
                offset_of!(SessionOptions, baud_rate),
                offset_of!(SessionOptions, callbacks),
            ]
        );
        assert_eq!(
            blisp_sys_flash_options_layout,
            [
                size_of::<FlashOptions>(),
                offset_of!(FlashOptions, config_name),
                offset_of!(FlashOptions, config_data),
                offset_of!(FlashOptions, config_size_bytes),
                offset_of!(FlashOptions, allow_default),
            ]
        );
        assert_eq!(
            blisp_sys_session_info_layout,
            [
                size_of::<SessionInfo>(),
                offset_of!(SessionInfo, boot_rom_version),
                offset_of!(SessionInfo, boot_rom_version_known),
                offset_of!(SessionInfo, chip_id),
                offset_of!(SessionInfo, chip_id_size_bytes),
                offset_of!(SessionInfo, jedec_id),
                offset_of!(SessionInfo, jedec_id_known),
                offset_of!(SessionInfo, capacity_bytes),
                offset_of!(SessionInfo, sector_size_bytes),
            ]
        );
        assert_eq!(
            blisp_sys_port_info_layout,
            [
                size_of::<PortInfo>(),
                offset_of!(PortInfo, name),
                offset_of!(PortInfo, description),
                offset_of!(PortInfo, has_usb_ids),
                offset_of!(PortInfo, usb_vendor_id),
                offset_of!(PortInfo, usb_product_id),
            ]
        );
        assert_eq!(
            blisp_sys_firmware_layout_layout,
            [
                size_of::<FirmwareLayout>(),
                offset_of!(FirmwareLayout, header),
                offset_of!(FirmwareLayout, payload),
                size_of::<FlashRange>(),
                offset_of!(FlashRange, address),
                offset_of!(FlashRange, length_bytes),
            ]
        );
    }

    #[test]
    fn enums_match_the_headers() {
        assert_eq!(blisp_sys_enum_sizes, [size_of::<c_int>(); 5]);
        assert_eq!(
            blisp_sys_return_codes,
            [
                OK,
                ERR_UNKNOWN,
                ERR_NO_RESPONSE,
                ERR_DEVICE_NOT_FOUND,
                ERR_CANT_OPEN_DEVICE,
                ERR_NO_AUTO_FIND_AVAILABLE,
                ERR_PENDING,
                ERR_CHIP_ERR,
                ERR_INVALID_CHIP_TYPE,
                ERR_OUT_OF_MEMORY,
                ERR_INVALID_COMMAND,
                ERR_CANT_OPEN_FILE,
                ERR_NOT_IMPLEMENTED,
                ERR_API_ERROR,
                ERR_VERIFY_FAILED,
                ERR_INVALID_RESPONSE,
                ERR_FLASH_CONFIG,
                ERR_CANCELLED,
                ERR_TIMEOUT,
                ERR_INVALID_FILE,
                EASY_ERR_TRANSPORT_ERROR,
                EASY_ERR_CHECK_IMAGE_FAILED,
            ]
        );
        assert_eq!(
            blisp_sys_enum_values,
            [
                LOG_ERROR,
                LOG_WARN,
                LOG_INFO,
                LOG_DEBUG,
                STAGE_PREPARE,
                STAGE_ERASE,
                STAGE_BOOT_HEADER,
                STAGE_WRITE,
                STAGE_READ,
                FIRMWARE_BIN,
                FIRMWARE_HEX,
                FIRMWARE_DFU,
                CHIP_BL60X,
                CHIP_BL70X,
                CHIP_BL606P,
                CHIP_BL808,
            ]
        );
    }

    #[test]
    fn loads_and_places_a_bl606p_binary() {
        let code = [1u8, 2, 3, 4];
        let mut firmware = std::ptr::null_mut();
        // SAFETY: The input and output buffers live through the call. The
        // returned firmware owns the header and payload until freed below.
        unsafe {
            assert_eq!(
                blisp_firmware_load(
                    FIRMWARE_BIN,
                    code.as_ptr(),
                    code.len(),
                    CHIP_BL606P,
                    std::ptr::null(),
                    &mut firmware
                ),
                OK
            );
            assert!(!firmware.is_null());
            assert_eq!(blisp_firmware_get_chip(firmware), CHIP_BL606P);
            // PineVoice FW starts at 0x10000, with 4 KiB reserved for boot info.
            assert_eq!(
                blisp_firmware_place_partition(firmware, c"fw".as_ptr(), 0x10000),
                OK
            );
            let layout = blisp_firmware_get_layout(firmware);
            assert_eq!(layout.header.address, 0x10000);
            assert_eq!(layout.header.length_bytes, 352);
            assert_eq!(layout.payload.address, 0x11000);
            assert_eq!(layout.payload.length_bytes as usize, code.len());
            assert_eq!(
                std::slice::from_raw_parts(blisp_firmware_get_header(firmware), 4),
                b"BFNP"
            );
            assert_eq!(
                std::slice::from_raw_parts(blisp_firmware_get_payload(firmware), code.len()),
                code
            );
            blisp_firmware_free(firmware);
        }
    }
}
