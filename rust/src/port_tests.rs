// Host tests for ColorOS 17 V12 & Samsung Galaxy A52s 5G charger HAL logic.
#[cfg(test)]
use crate::bypass::{self, BypassInputs};
use crate::charger::Charger;
use crate::constants::{self, ChargeTechnology};
use crate::fastcharge::FastChargeDetector;
use crate::nodes::{c_atoi, parse_strict_i32};

fn node_for(
    game_switch: i32,
    game_target: i32,
    up_limit_enabled: i32,
    up_limit_percent: i32,
    capacity: i32,
) -> i32 {
    let inputs = BypassInputs {
        game_switch,
        game_target_percent: game_target,
        up_limit_enabled,
        up_limit_percent,
        capacity,
    };
    let mut value = -1;
    bypass::decide(&inputs, &mut value);
    value
}

#[test]
fn parse_game_toggle() {
    let mut target = 0;
    assert_eq!(bypass::parse_game_toggle("1+switch=1", &mut target), 1);
    assert_eq!(target, 0);
    target = 0;
    assert_eq!(bypass::parse_game_toggle("1+switch=0", &mut target), 0);
    target = 0;
    assert_eq!(bypass::parse_game_toggle("20+switch=1", &mut target), 1);
    assert_eq!(target, 20);
}

#[test]
fn parse_up_limit() {
    let mut state = -1;
    let mut percent = 0;
    bypass::parse_up_limit("2++0+80", &mut state, &mut percent);
    assert_eq!(state, 0);
    assert_eq!(percent, 80);
    bypass::parse_up_limit("2++1+80", &mut state, &mut percent);
    assert_eq!(state, 1);
    assert_eq!(percent, 80);
}

#[test]
fn bypass_policy_cases() {
    assert_eq!(node_for(1, 20, -1, 0, 50), 1);
    assert_eq!(node_for(0, 20, -1, 0, 50), 0);
    assert_eq!(node_for(1, 40, -1, 0, 20), 0);
    assert_eq!(node_for(1, 40, -1, 0, 40), 1);
    assert_eq!(node_for(1, 40, -1, 0, 41), 1);
    assert_eq!(node_for(1, 40, -1, 0, 39), 0);
    assert_eq!(node_for(-1, 0, 1, 80, 79), 0);
    assert_eq!(node_for(-1, 0, 1, 80, 80), 1);
    assert_eq!(node_for(-1, 0, 0, 80, 90), 0);
    assert_eq!(node_for(1, 0, 1, 80, 79), 1);
    assert_eq!(node_for(1, 0, 1, 80, 80), 1);
    assert_eq!(node_for(1, 40, -1, 0, -1), 0);
}

#[test]
fn bypass_low_battery_floor() {
    assert_eq!(node_for(1, 0, -1, 0, 5), 0);
    assert_eq!(node_for(1, 0, -1, 0, 14), 0);
    assert_eq!(node_for(1, 0, -1, 0, 15), 1);

    // Default BypassInputs must indicate "nothing requested" (decide == false).
    let def = BypassInputs::default();
    let mut val = -1;
    assert!(!bypass::decide(&def, &mut val));
}

#[test]
fn cooldown_monotonic_and_hv_err_rejected() {
    assert!(!crate::fastcharge::is_samsung_hv_fast_type("HV_ERR"));
    assert!(crate::fastcharge::is_samsung_hv_fast_type("AFC"));
    assert!(crate::fastcharge::is_samsung_hv_fast_type("HV_MAINS"));

    let tmp = std::env::temp_dir().join(format!("oplus_siop_test_{}", std::process::id()));
    std::fs::write(&tmp, "100").unwrap();
    // SAFETY: unit test runs single-key env var scoped to this temp file.
    unsafe { std::env::set_var("OPLUS_CHARGER_SIOP_NODE", &tmp) };
    let c = Charger::new();
    for (level, want) in [
        ("0", "100"),
        ("1", "90"),
        ("5", "50"),
        ("9", "10"),
        ("10", "10"),
        ("15", "10"),
        ("32", "10"),
        ("100", "10"),
    ] {
        // Regular temp files do not auto-truncate on O_WRONLY like sysfs nodes do.
        std::fs::write(&tmp, "").unwrap();
        assert!(c.setChargerCoolDown(level) > 0);
        let got = std::fs::read_to_string(&tmp).unwrap();
        assert_eq!(got, want, "cool_down={level}");
    }
    unsafe { std::env::remove_var("OPLUS_CHARGER_SIOP_NODE") };
    let _ = std::fs::remove_file(&tmp);

    // Non-charging JSON must report chargeTimeRemaining == 0 (never -1).
    let json = c.txn_getChgConfig_with_version(30, "", 1, 12);
    assert!(json.contains("\"chargeTimeRemaining\":0,"), "got: {json}");
}

#[test]
fn c_atoi_and_strict_int_parsing() {
    assert_eq!(c_atoi(b"0"), 0);
    assert_eq!(c_atoi(b"42"), 42);
    assert_eq!(c_atoi(b"  7"), 7);
    assert_eq!(c_atoi(b"\t-13"), -13);
    assert_eq!(c_atoi(b"+9x"), 9);
    assert_eq!(c_atoi(b"9999999999999"), i32::MAX);

    assert_eq!(parse_strict_i32("0"), Some(0));
    assert_eq!(parse_strict_i32(" 42\n"), Some(42));
    assert_eq!(parse_strict_i32("-10"), Some(-10));
    assert_eq!(parse_strict_i32("100abc"), None);
    assert_eq!(parse_strict_i32(""), None);
    assert_eq!(parse_strict_i32("   "), None);
}

#[test]
fn a52s_thresholds_and_sentinels() {
    assert_eq!(constants::K_READ_ERROR, i32::MIN);
    assert_eq!(constants::K_IO_ERROR, i32::MIN + 2);
    assert_eq!(constants::K_PARSE_ERROR, i32::MIN);
    assert_eq!(constants::K_WRITE_ERROR, 0x8000_0003u32 as i32);
    assert_eq!(constants::K_FAST_CHARGE_WATTS, 15);
    assert_eq!(constants::K_SUPER_VOOC_WATTS, 25);
    assert_eq!(FastChargeDetector::classify_watts(0), ChargeTechnology::Unknown);
    assert_eq!(FastChargeDetector::classify_watts(10), ChargeTechnology::Unknown);
    assert_eq!(FastChargeDetector::classify_watts(14), ChargeTechnology::Unknown);
    assert_eq!(FastChargeDetector::classify_watts(15), ChargeTechnology::Vooc);
    assert_eq!(FastChargeDetector::classify_watts(24), ChargeTechnology::Vooc);
    assert_eq!(FastChargeDetector::classify_watts(25), ChargeTechnology::Svooc);
    assert_eq!(FastChargeDetector::classify_watts(45), ChargeTechnology::Svooc);
}

#[test]
fn v12_new_methods_and_validation() {
    let c = Charger::new();
    let hboost = c.txn_queryRgcpHboostInfo();
    assert!(hboost.contains("boost_ic_type=-1\n"));
    assert!(hboost.contains("boost_deviceid=-1\n"));
    assert!(hboost.contains("boost_cv=0\n"));

    assert_eq!(c.txn_setCV(1000, 0), "FAIL");
    assert_eq!(c.txn_setCV(6000, 1), "FAIL");
    assert_eq!(c.txn_setCV(4400, 0), "FAIL"); // no /sys/class/oplus_chg/common/boost_cv

    assert_eq!(c.txn_getDeepSleepClustersSleepWake(), "");

    assert_eq!(c.txn_getPowerbankInfo("", 1), "-1");
    assert_eq!(c.txn_getPowerbankInfo("fixed", 0), "-1");
    assert_eq!(c.txn_getPowerbankInfo("fixed", 3), "-1");
    assert_eq!(c.txn_getPowerbankInfo("bogus", 1), "-1");
    assert_eq!(c.txn_getPowerbankInfo("fixed", 1), "-1");
    assert_eq!(c.txn_getPowerbankInfo("update", 2), "-1");

    // Strict input validation rejects garbage strings.
    assert_eq!(c.setChargerCoolDown("1abc"), -1);
    assert_eq!(c.setChargerCoolDown("-1"), -1);
    assert_eq!(c.setChargerCoolDown("101"), -1);
    assert_eq!(c.txn_setPsyOtgSwitch("1abc"), -1);
    assert_eq!(c.txn_setPsyOtgSwitch("2"), -1);
    assert_eq!(c.txn_setPsyMmiChgEn("0abc"), -1);
    assert_eq!(c.setShipMode("1x"), -1);
}

#[test]
fn missing_node_propagates_error_without_fabricated_success() {
    use crate::constants::K_READ_ERROR;
    use crate::nodes::{probe_node, read_int_probed, write_node_probed};
    const MISSING: &str = "/sys/class/oplus_chg/no_such_charger_node";
    assert_eq!(probe_node(MISSING, false), Err(K_READ_ERROR));
    assert_eq!(probe_node(MISSING, true), Err(K_READ_ERROR));
    assert_eq!(read_int_probed(MISSING), K_READ_ERROR);
    assert_eq!(write_node_probed(MISSING, None, "1"), K_READ_ERROR);
    assert_eq!(write_node_probed(MISSING, None, ""), K_READ_ERROR);
}

#[test]
fn readable_node_probe_succeeds_and_a52s_logical_probe_reports_absence_on_host() {
    use crate::nodes::{probe_node, samsung_a52s};
    assert!(probe_node("/proc/self/status", false).is_ok());
    assert_eq!(samsung_a52s::probe("no_such_logical_node"), None);
    let (_, missing) = samsung_a52s::probe_all();
    assert!(missing.contains(&"batt_slate_mode") || samsung_a52s::probe("batt_slate_mode").is_some());
}

#[test]
fn active_bypass_policy_returns_to_idle_when_disabled() {
    let c = Charger::new();
    assert!(!c.has_active_bypass_policy());

    // Enabling 80% charge limit activates polling; disabling it returns to idle.
    c.txn_setChgConfig(14, "2++1+80", 1);
    assert!(c.has_active_bypass_policy());
    c.txn_setChgConfig(14, "2++0+80", 1);
    assert!(
        !c.has_active_bypass_policy(),
        "disabling 80% limit (up_limit_enabled=0) must return monitor to idle"
    );

    // Enabling GameSpace bypass activates polling; disabling it returns to idle.
    c.txn_setChgConfig(25, "1+switch=1", 1);
    assert!(c.has_active_bypass_policy());
    c.txn_setChgConfig(25, "1+switch=0", 1);
    assert!(
        !c.has_active_bypass_policy(),
        "disabling GameSpace bypass (game_switch=0) must return monitor to idle"
    );

    // MMI disable activates polling; MMI enable returns to idle.
    c.txn_setPsyMmiChgEn("0");
    assert!(c.has_active_bypass_policy());
    c.txn_setPsyMmiChgEn("1");
    assert!(!c.has_active_bypass_policy());
}
