// props.rs - vendor-scoped Android system property helpers (no persist.sys.*).

use std::ffi::CString;
use std::os::raw::c_char;

use crate::constants::a52s;

const PROP_VALUE_MAX: usize = 92;

#[cfg(target_os = "android")]
unsafe extern "C" {
    fn __system_property_get(name: *const c_char, value: *mut c_char) -> i32;
}

#[cfg(not(target_os = "android"))]
unsafe fn __system_property_get(_name: *const c_char, _value: *mut c_char) -> i32 {
    0
}

fn read_prop(key: &str) -> Option<String> {
    let c = CString::new(key).ok()?;
    let mut buf = vec![0u8; PROP_VALUE_MAX];
    let n = unsafe { __system_property_get(c.as_ptr(), buf.as_mut_ptr() as *mut c_char) };
    if n <= 0 {
        return None;
    }
    buf.truncate(n as usize);
    String::from_utf8(buf).ok()
}

/// Centralized verbose-logging gate (strictly vendor-scoped to avoid Treble system_prop AVCs).
pub fn debug_enabled() -> bool {
    read_prop("persist.vendor.rianixia.debug")
        .map(|value| value == "1" || value == "true")
        .unwrap_or(false)
}

pub fn is_bypass_prop_enabled() -> bool {
    read_prop(a52s::BYPASS_PROP)
        .map(|v| v == "1")
        .unwrap_or(false)
}

pub fn parse_oplus_major_version(raw: &str) -> Option<u32> {
    let trimmed = raw.trim().trim_start_matches(['v', 'V']);
    let major = trimmed.split('.').next()?;
    if major.is_empty() || !major.bytes().all(|b| b.is_ascii_digit()) {
        return None;
    }
    major.parse::<u32>().ok()
}
