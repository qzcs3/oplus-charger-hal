// nodes.rs - node I/O helpers with strict integer parsing and A52s SM7325 probes.

use std::fs;
use std::io::{Read, Write};

use crate::constants::{a52s, K_IO_ERROR, K_READ_ERROR, K_WRITE_ERROR};

/// Strict end-of-string integer parsing (rejects trailing garbage such as "100abc").
pub fn parse_strict_i32(raw: &str) -> Option<i32> {
    let trimmed = raw.trim();
    if trimmed.is_empty() {
        return None;
    }
    trimmed.parse::<i32>().ok()
}

pub fn c_atoi(buf: &[u8]) -> i32 {
    let mut i = 0;
    while i < buf.len()
        && (buf[i] == b' ' || buf[i] == b'\t' || buf[i] == b'\n' || buf[i] == b'\r')
    {
        i += 1;
    }
    let mut neg = false;
    if i < buf.len() && (buf[i] == b'+' || buf[i] == b'-') {
        neg = buf[i] == b'-';
        i += 1;
    }
    let mut v: i64 = 0;
    while i < buf.len() && buf[i].is_ascii_digit() {
        v = v * 10 + (buf[i] - b'0') as i64;
        i += 1;
    }
    let v = if neg { -v } else { v };
    v.clamp(i32::MIN as i64, i32::MAX as i64) as i32
}

fn read_int_once(path: &str) -> Result<i32, i32> {
    let mut file = match fs::File::open(path) {
        Ok(f) => f,
        Err(_) => return Err(K_READ_ERROR),
    };
    let mut buf = [0u8; 32];
    let n = match file.read(&mut buf) {
        Ok(n) => n,
        Err(_) => return Err(K_IO_ERROR),
    };
    let s = String::from_utf8_lossy(&buf[..n]);
    match parse_strict_i32(&s) {
        Some(v) if v != K_READ_ERROR => Ok(v),
        _ => Err(K_READ_ERROR),
    }
}

pub fn read_node_int(primary: &str, secondary: Option<&str>) -> i32 {
    match read_int_once(primary) {
        Ok(v) => v,
        Err(_) => match secondary {
            Some(sec) => match read_int_once(sec) {
                Ok(v) => v,
                Err(e) => e,
            },
            None => K_READ_ERROR,
        },
    }
}

pub fn read_node_int_single(path: &str) -> i32 {
    match read_int_once(path) {
        Ok(v) => v,
        Err(e) => e,
    }
}

pub fn read_node_str(primary: &str, secondary: Option<&str>) -> String {
    for path in [Some(primary), secondary].into_iter().flatten() {
        if let Some(s) = read_str_raw(path) {
            if !s.is_empty() {
                return s;
            }
        }
    }
    String::new()
}

pub fn read_node_str_single(path: &str) -> String {
    read_str_raw(path).unwrap_or_default()
}

fn read_str_raw(path: &str) -> Option<String> {
    let mut file = fs::File::open(path).ok()?;
    let mut buf = [0u8; 512];
    let n = file.read(&mut buf).ok()?;
    let end = n.min(511);
    let mut s = String::from_utf8_lossy(&buf[..end]).into_owned();
    while s.ends_with('\n') || s.ends_with('\r') {
        s.pop();
    }
    Some(s)
}

pub fn write_node(primary: &str, secondary: Option<&str>, value: &str) -> i32 {
    let bytes = value.as_bytes();
    if bytes.is_empty() || bytes.len() > 16 {
        return -1;
    }
    let file = fs::OpenOptions::new()
        .write(true)
        .open(primary)
        .ok()
        .or_else(|| secondary.and_then(|s| fs::OpenOptions::new().write(true).open(s).ok()));
    let mut file = match file {
        Some(f) => f,
        None => return K_READ_ERROR,
    };
    match file.write(bytes) {
        Ok(n) => n as i32,
        Err(_) => K_WRITE_ERROR,
    }
}

pub fn read_int_path(path: &str) -> i32 {
    read_node_int_single(path)
}

pub fn read_string_path(path: &str) -> String {
    read_node_str_single(path)
}

pub fn write_string_path(path: &str, value: &str) -> bool {
    let mut file = match fs::OpenOptions::new().write(true).open(path) {
        Ok(f) => f,
        Err(_) => return false,
    };
    match file.write(value.as_bytes()) {
        Ok(n) => n == value.len(),
        Err(_) => false,
    }
}

pub fn node_exists(path: &str) -> bool {
    fs::metadata(path).is_ok()
}

pub fn clamp0(v: i32) -> i32 {
    if is_error(v) {
        0
    } else {
        v
    }
}

pub fn is_error(v: i32) -> bool {
    v == K_READ_ERROR || v == K_IO_ERROR
}

pub fn probe_node(path: &str, write: bool) -> Result<(), i32> {
    let ok = if write {
        fs::OpenOptions::new().write(true).open(path).is_ok()
    } else {
        fs::File::open(path).is_ok()
    };
    if ok {
        Ok(())
    } else {
        Err(K_READ_ERROR)
    }
}

pub fn read_int_probed(path: &str) -> i32 {
    if let Err(e) = probe_node(path, false) {
        return e;
    }
    read_int_path(path)
}

pub fn read_int_pair_probed(primary: &str, secondary: Option<&str>) -> i32 {
    let primary_ok = probe_node(primary, false).is_ok();
    let secondary_ok = secondary.map_or(false, |s| probe_node(s, false).is_ok());
    if !primary_ok && !secondary_ok {
        return K_READ_ERROR;
    }
    read_node_int(primary, secondary)
}

pub fn write_node_probed(primary: &str, secondary: Option<&str>, value: &str) -> i32 {
    let accessible = probe_node(primary, true).is_ok()
        || secondary.map_or(false, |s| probe_node(s, true).is_ok());
    if !accessible {
        return K_READ_ERROR;
    }
    write_node(primary, secondary, value)
}

/// Parse Samsung sec_battery `voter_status` summary line (e.g. `IV: voter=... v=5000`).
pub fn read_voter_value(prefix: &str) -> Option<i32> {
    let text = fs::read_to_string(a52s::BATTERY_VOTER_STATUS).ok()?;
    let needle = format!("{prefix}: voter=");
    for line in text.lines() {
        if line.starts_with(&needle) {
            let v_part = line.split(" v=").nth(1)?;
            return parse_strict_i32(v_part);
        }
    }
    None
}

/// Canonical Samsung A52s SM7325 charger sysfs probes.
pub mod samsung_a52s {
    use super::probe_node;
    use crate::constants::a52s;

    pub const NODES: &[(&str, &str)] = &[
        ("batt_slate_mode", a52s::BATTERY_SLATE_MODE),
        ("hv_charger_status", a52s::BATTERY_HV_CHARGER_STATUS),
        ("direct_charging_status", a52s::BATTERY_DIRECT_CHARGING_STATUS),
        ("fg_asoc", a52s::BATTERY_FG_ASOC),
        ("time_to_full_now", a52s::BATTERY_TIME_TO_FULL_NOW),
        ("ccic_water", a52s::CCIC_WATER),
    ];

    pub fn probe(logical: &str) -> Option<&'static str> {
        NODES
            .iter()
            .find(|(name, _)| *name == logical)
            .and_then(|(_, path)| probe_node(path, false).ok().map(|_| *path))
    }

    pub fn probe_all() -> (Vec<&'static str>, Vec<&'static str>) {
        let mut present = Vec::new();
        let mut missing = Vec::new();
        for (name, _) in NODES {
            if probe(name).is_some() {
                present.push(*name);
            } else {
                missing.push(*name);
            }
        }
        (present, missing)
    }
}
