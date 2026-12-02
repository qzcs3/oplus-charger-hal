// m0.rs - the OS/interface profile resolver (module M0).
//
// Filesystem-first VINTF manifest detection (never reads ro.build.* props).
// Parses <version> from either /odm/etc/vintf/manifest/manifest_oplus_charger_aidl.xml
// or /vendor/etc/vintf/manifest/manifest_oplus_charger_aidl.xml so ColorOS 17 V12
// installed on Samsung A52s /vendor resolves cleanly to V12.
//
//   <version>12</version> -> ColorOS 17 (V12, hash 868f0bbef40e886a9d0f2c16520c828858cc2980)
//   <version>11</version> -> ColorOS 16 (V11, hash 046dfc7a9ca30bfca848ced6e9474f47437b0db7)
//   <version>9</version>  -> ColorOS 16 (V9,  hash 158dcbbfec4d4f60e5eef140694923c347514336)
//   <version>6</version>  -> ColorOS 15 (V6,  hash ede5e600328119dbf1c38269f810a3fdce74029f)
//   absent                -> fail-safe ColorOS 17 V12

use std::path::Path;
use std::sync::OnceLock;

pub const ODM_MANIFEST: &str =
    "/odm/etc/vintf/manifest/manifest_oplus_charger_aidl.xml";
pub const VENDOR_MANIFEST: &str =
    "/vendor/etc/vintf/manifest/manifest_oplus_charger_aidl.xml";

pub const OS15_VERSION: i32 = 6;
pub const OS15_HASH: &str = "ede5e600328119dbf1c38269f810a3fdce74029f";
pub const OS16_V9_VERSION: i32 = 9;
pub const OS16_V9_HASH: &str = "158dcbbfec4d4f60e5eef140694923c347514336";
pub const OS16_V11_VERSION: i32 = 11;
pub const OS16_V11_HASH: &str = "046dfc7a9ca30bfca848ced6e9474f47437b0db7";
pub const COS17_V12_VERSION: i32 = 12;
pub const COS17_V12_HASH: &str = "868f0bbef40e886a9d0f2c16520c828858cc2980";

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum ApiFamily {
    Os15V6,
    Os16V9,
    Os16V11,
    Cos17V12,
    Unknown,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub struct Profile {
    pub family: ApiFamily,
    pub version: i32,
    pub hash: &'static str,
}

impl Default for Profile {
    fn default() -> Self {
        Self {
            family: ApiFamily::Unknown,
            version: COS17_V12_VERSION,
            hash: COS17_V12_HASH,
        }
    }
}

fn profile_for_version(version: i32) -> Profile {
    match version {
        OS15_VERSION => Profile {
            family: ApiFamily::Os15V6,
            version: OS15_VERSION,
            hash: OS15_HASH,
        },
        OS16_V9_VERSION => Profile {
            family: ApiFamily::Os16V9,
            version: OS16_V9_VERSION,
            hash: OS16_V9_HASH,
        },
        OS16_V11_VERSION => Profile {
            family: ApiFamily::Os16V11,
            version: OS16_V11_VERSION,
            hash: OS16_V11_HASH,
        },
        _ => Profile {
            family: ApiFamily::Cos17V12,
            version: COS17_V12_VERSION,
            hash: COS17_V12_HASH,
        },
    }
}

/// Pure resolver used by unit tests and runtime detection.
/// `odm`/`vendor` are manifest contents; `None` means absent.
pub fn profile_from_manifests(odm: Option<&str>, vendor: Option<&str>) -> Profile {
    if let Some(text) = odm {
        let version = version_from_str(text).unwrap_or(COS17_V12_VERSION);
        return profile_for_version(version);
    }
    if let Some(text) = vendor {
        let version = version_from_str(text).unwrap_or(OS15_VERSION);
        return profile_for_version(version);
    }
    Profile::default()
}

pub(crate) fn version_from_str(text: &str) -> Option<i32> {
    let start = text.find("<version>")? + "<version>".len();
    let end = start + text[start..].find("</version>")?;
    text[start..end].trim().parse::<i32>().ok()
}

pub fn detect() -> Profile {
    if let Ok(p) = std::env::var("OPLUS_CHARGER_PROFILE") {
        match p.as_str() {
            "os15_v6" => return profile_for_version(OS15_VERSION),
            "os16_v9" => return profile_for_version(OS16_V9_VERSION),
            "os16_v11" => return profile_for_version(OS16_V11_VERSION),
            "cos17_v12" => return profile_for_version(COS17_V12_VERSION),
            _ => {}
        }
    }
    let odm = if Path::new(ODM_MANIFEST).exists() {
        std::fs::read_to_string(ODM_MANIFEST).ok().or_else(|| Some(String::new()))
    } else {
        None
    };
    let vendor = if Path::new(VENDOR_MANIFEST).exists() {
        std::fs::read_to_string(VENDOR_MANIFEST).ok().or_else(|| Some(String::new()))
    } else {
        None
    };
    profile_from_manifests(odm.as_deref(), vendor.as_deref())
}

static PROFILE: OnceLock<Profile> = OnceLock::new();

pub fn current_profile() -> &'static Profile {
    PROFILE.get_or_init(detect)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn odm_manifest_selects_cos17_v12() {
        let p = profile_from_manifests(Some("<hal><version>12</version></hal>"), None);
        assert_eq!(p.family, ApiFamily::Cos17V12);
        assert_eq!(p.version, 12);
        assert_eq!(p.hash, COS17_V12_HASH);
    }

    #[test]
    fn vendor_manifest_selects_cos17_v12_on_a52s() {
        let p = profile_from_manifests(None, Some("<hal><version>12</version></hal>"));
        assert_eq!(p.family, ApiFamily::Cos17V12);
        assert_eq!(p.version, 12);
        assert_eq!(p.hash, COS17_V12_HASH);
    }

    #[test]
    fn odm_manifest_selects_os16_v11() {
        let p = profile_from_manifests(Some("<hal><version>11</version></hal>"), None);
        assert_eq!(p.family, ApiFamily::Os16V11);
        assert_eq!(p.version, 11);
        assert_eq!(p.hash, OS16_V11_HASH);
    }

    #[test]
    fn vendor_manifest_selects_os15_v6() {
        let p = profile_from_manifests(None, Some("<hal><version>6</version></hal>"));
        assert_eq!(p.family, ApiFamily::Os15V6);
        assert_eq!(p.version, 6);
        assert_eq!(p.hash, OS15_HASH);
    }

    #[test]
    fn odm_wins_over_vendor() {
        let p = profile_from_manifests(
            Some("<hal><version>12</version></hal>"),
            Some("<hal><version>6</version></hal>"),
        );
        assert_eq!(p.version, 12);
    }

    #[test]
    fn v9_manifest_selects_its_hash() {
        let p = profile_from_manifests(Some("<hal><version>9</version></hal>"), None);
        assert_eq!(p.family, ApiFamily::Os16V9);
        assert_eq!(p.version, 9);
        assert_eq!(p.hash, OS16_V9_HASH);
    }

    #[test]
    fn missing_manifests_fail_safe_to_cos17_v12() {
        let p = profile_from_manifests(None, None);
        assert_eq!(p.family, ApiFamily::Unknown);
        assert_eq!(p.version, 12);
        assert_eq!(p.hash, COS17_V12_HASH);
    }
}
