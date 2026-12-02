// charger/mod.rs - ColorOS 17 V12 ICharger implementation for Samsung Galaxy A52s 5G.
#![allow(non_snake_case)]

use std::collections::HashMap;
use std::sync::atomic::{AtomicI32, Ordering};
use std::sync::Mutex;

mod accessors;
mod bridge;
use crate::bypass::{self, BypassInputs};
use crate::constants::{self, a52s};
use crate::fastcharge::FastChargeDetector;
use crate::json_config::{self, ChgFuncFlag, UpdateInputs};
use crate::monitor::libc;
use crate::nodes;
use crate::props;
use crate::testkit::KernelTest;
use crate::txn::TestKitResult;

#[derive(Default)]
pub struct ChargerState {
    pub custom_select_chg_mode: i32,
    pub smart_chg_mode: i32,
    pub gsm_call_mode: i32,
    pub bcc_exp_status: i32,
    pub bms_heating_status: i32,
    pub bms_heating_running_status: i32,
    pub chg_exchange_mesg_init: i32,
    pub chg_exchange_soh_mesg_init: i32,
    pub ui_soh_value: i32,
    pub screen_status: i32,
    pub battery_log_push: i32,
    pub chg_rus_config: i32,
    pub wireless_pen_soc: i32,
    pub wls_third_partition_info: i32,
    pub uisoh_debug_info: String,
    pub chg_config: HashMap<i32, String>,
    pub usb_eye_diagram: HashMap<i32, String>,
    pub bypass: BypassInputs,
    pub mmi_charging_disabled: i32,
}

static OTG_SWITCH_STATE: AtomicI32 = AtomicI32::new(0);

pub struct Charger {
    pub(crate) state: Mutex<ChargerState>,
    fast_charge: Mutex<FastChargeDetector>,
    running: std::sync::atomic::AtomicBool,
    wake_fd: i32,
}

impl Drop for Charger {
    fn drop(&mut self) {
        if self.wake_fd >= 0 {
            unsafe {
                libc::close(self.wake_fd);
            }
            self.wake_fd = -1;
        }
    }
}

impl Default for Charger {
    fn default() -> Self {
        Self::new()
    }
}

impl Charger {
    pub fn new() -> Self {
        let wake_fd = unsafe { libc::eventfd(0, libc::EFD_NONBLOCK | libc::EFD_CLOEXEC) };
        Self {
            state: Mutex::new(ChargerState::default()),
            fast_charge: Mutex::new(FastChargeDetector::new()),
            running: std::sync::atomic::AtomicBool::new(false),
            wake_fd,
        }
    }

    pub(crate) fn running(&self) -> bool {
        self.running.load(Ordering::Relaxed)
    }

    pub fn set_running(&self, v: bool) {
        self.running.store(v, Ordering::Relaxed);
        if !v {
            self.wake_monitor();
        }
    }

    pub(crate) fn wake_fd(&self) -> i32 {
        self.wake_fd
    }

    pub(crate) fn wake_monitor(&self) {
        if self.wake_fd >= 0 {
            let one: u64 = 1;
            unsafe {
                libc::write(
                    self.wake_fd,
                    (&one as *const u64) as *const libc::c_void,
                    std::mem::size_of::<u64>(),
                );
            }
        }
    }

    pub(crate) fn lock_state(&self) -> std::sync::MutexGuard<'_, ChargerState> {
        self.state.lock().unwrap_or_else(|e| e.into_inner())
    }

    pub(crate) fn read_int_path(path: &str) -> i32 {
        nodes::read_int_path(path)
    }

    pub(crate) fn read_string_path(path: &str) -> String {
        nodes::read_string_path(path)
    }

    pub(crate) fn write_string_path(path: &str, value: &str) -> bool {
        nodes::write_string_path(path, value)
    }

    pub(crate) fn capacity_node_path() -> String {
        std::env::var("OPLUS_CHARGER_CAPACITY_PATH")
            .ok()
            .filter(|v| !v.is_empty())
            .unwrap_or_else(|| a52s::BATTERY_CAPACITY.to_string())
    }

    pub(crate) fn bypass_node_path() -> String {
        std::env::var("OPLUS_CHARGER_BYPASS_NODE")
            .ok()
            .filter(|v| !v.is_empty())
            .unwrap_or_else(|| a52s::BATTERY_SLATE_MODE.to_string())
    }

    fn passthrough_node_path() -> String {
        std::env::var("OPLUS_CHARGER_PASSTHROUGH_NODE")
            .ok()
            .filter(|v| !v.is_empty())
            .unwrap_or_else(|| a52s::BATTERY_PASS_THROUGH.to_string())
    }

    fn append_int(out: &mut String, key: &str, value: i32) {
        out.push_str(key);
        out.push('=');
        out.push_str(&value.to_string());
        out.push('\n');
    }

    fn append_string(out: &mut String, key: &str, value: &str) {
        out.push_str(key);
        out.push('=');
        out.push_str(value);
        out.push('\n');
    }

    fn fast_charge_refresh(&self) {
        if let Ok(mut fc) = self.fast_charge.lock() {
            fc.refresh();
        }
    }

    fn fast_charge_refresh_if_stale(&self) {
        if let Ok(mut fc) = self.fast_charge.lock() {
            fc.refresh_if_stale(250);
        }
    }

    pub(crate) fn fast_charge_refresh_pub(&self) {
        self.fast_charge_refresh();
    }

    pub(crate) fn fast_charge_watts_pub(&self) -> i32 {
        self.fast_charge_watts()
    }

    fn fast_charge_fast(&self) -> i32 {
        self.fast_charge
            .lock()
            .map(|f| f.get_fast_charge())
            .unwrap_or(0)
    }

    fn fast_charge_type(&self) -> constants::ChargeTechnology {
        self.fast_charge
            .lock()
            .map(|f| f.get_fast_chg_type())
            .unwrap_or(constants::ChargeTechnology::Unknown)
    }

    fn fast_charge_watts(&self) -> i32 {
        self.fast_charge
            .lock()
            .map(|f| f.get_power_watts())
            .unwrap_or(0)
    }

    fn fast_charge_pump(&self) -> bool {
        self.fast_charge
            .lock()
            .map(|f| f.is_pump_engaged())
            .unwrap_or(false)
    }

    fn external_charge_technology(&self) -> i32 {
        constants::to_external_charge_technology(self.fast_charge_type())
    }

    fn is_power_online() -> bool {
        nodes::clamp0(Self::read_int_path(a52s::AC_ONLINE)) > 0
            || nodes::clamp0(Self::read_int_path(a52s::USB_ONLINE)) > 0
            || nodes::clamp0(Self::read_int_path(a52s::WIRELESS_ONLINE)) > 0
    }

    fn read_charge_time_remaining_minutes() -> i32 {
        if Self::read_string_path(a52s::BATTERY_STATUS) != "Charging" {
            return 0;
        }
        let sec = Self::read_int_path(a52s::BATTERY_TIME_TO_FULL_NOW);
        if nodes::is_error(sec) || sec <= 0 {
            return 0;
        }
        (sec + 59) / 60
    }

    pub(crate) fn has_active_bypass_policy(&self) -> bool {
        let st = self.lock_state();
        st.bypass.game_switch == 1
            || st.bypass.up_limit_enabled == 1
            || st.mmi_charging_disabled != 0
    }

    pub(crate) fn apply_bypass_policy(&self, force: bool) -> i32 {
        let any_request;
        let value;
        let game_active;
        {
            let mut st = self.lock_state();
            st.bypass.capacity = Self::read_int_path(&Self::capacity_node_path());
            let mut v = 0;
            let any = bypass::decide(&st.bypass, &mut v);
            if st.mmi_charging_disabled != 0 {
                any_request = true;
                value = 1;
            } else {
                any_request = any;
                value = v;
            }
            game_active = st.bypass.game_switch == 1 && value == 1;
        }
        if !any_request && !force {
            return -1;
        }
        let bypass_path = Self::bypass_node_path();
        let current_node = Self::read_int_path(&bypass_path);
        if force || nodes::is_error(current_node) || (current_node != 0) != (value != 0) {
            let node = value.to_string();
            Self::write_string_path(&bypass_path, &node);
        }
        if game_active && nodes::clamp0(Self::read_int_path(a52s::BATTERY_DIRECT_CHARGING_STATUS)) > 0
        {
            Self::write_string_path(&Self::passthrough_node_path(), "1");
        } else {
            let pt_path = Self::passthrough_node_path();
            let current_pt = Self::read_int_path(&pt_path);
            if force || (!nodes::is_error(current_pt) && current_pt != 0) {
                Self::write_string_path(&pt_path, "0");
            }
        }
        value
    }

    fn bypass_charge_status() -> i32 {
        let value = Self::read_int_path(&Self::bypass_node_path());
        if nodes::is_error(value) {
            return props::is_bypass_prop_enabled() as i32;
        }
        i32::from(value != 0)
    }

    fn bypass_charge_supported() -> bool {
        nodes::node_exists(&Self::bypass_node_path())
    }
}

// ---------------------------------------------------------------------------
// The 134 ColorOS 17 V12 AIDL methods.
// ---------------------------------------------------------------------------

impl Charger {
    pub(crate) fn txn_getFastCharge(&self) -> i32 {
        self.fast_charge_refresh_if_stale();
        self.fast_charge_fast()
    }

    pub(crate) fn txn_getPsyFastChgType(&self) -> i32 {
        self.fast_charge_refresh_if_stale();
        self.fast_charge_type() as i32
    }

    pub(crate) fn txn_getPsyChargeTech(&self) -> i32 {
        self.fast_charge_refresh_if_stale();
        self.external_charge_technology()
    }

    pub(crate) fn txn_getBattVoocChgIng(&self) -> i32 {
        self.fast_charge_refresh_if_stale();
        i32::from(self.fast_charge_type() == constants::ChargeTechnology::Svooc)
    }

    pub(crate) fn txn_getCustomSelectChgMode(&self) -> i32 {
        self.lock_state().custom_select_chg_mode
    }

    pub(crate) fn txn_setCustomSelectChgMode(&self, a0: i32, a1: bool) -> i32 {
        self.lock_state().custom_select_chg_mode = if a1 { a0 } else { 0 };
        0
    }

    pub(crate) fn txn_getSmartChgMode(&self) -> i32 {
        self.lock_state().smart_chg_mode
    }

    pub(crate) fn txn_getBccExpStatus(&self) -> i32 {
        self.lock_state().bcc_exp_status
    }

    pub(crate) fn txn_setChgStatusToBcc(&self, a0: i32) -> i32 {
        self.lock_state().bcc_exp_status = a0;
        0
    }

    pub(crate) fn txn_getBmsHeatingStatus(&self) -> i32 {
        self.lock_state().bms_heating_status
    }

    pub(crate) fn txn_getBmsHeatingRunningStatus(&self) -> String {
        let v = self.lock_state().bms_heating_running_status;
        let mut out = String::new();
        Self::append_int(&mut out, "bms_heating_running_status", v);
        out
    }

    pub(crate) fn txn_chgExchangeMesgInit(&self) -> i32 {
        self.lock_state().chg_exchange_mesg_init = 1;
        0
    }

    pub(crate) fn txn_chgExchangeSohMesgInit(&self) -> i32 {
        self.lock_state().chg_exchange_soh_mesg_init = 1;
        0
    }

    pub(crate) fn txn_notifyScreenStatus(&self, a0: i32) -> i32 {
        self.lock_state().screen_status = a0;
        if a0 == 1 {
            self.fast_charge_refresh_if_stale();
        }
        0
    }

    pub(crate) fn txn_setChgRusConfig(&self, a0: &str) -> i32 {
        self.lock_state().chg_rus_config = nodes::parse_strict_i32(a0).unwrap_or(0);
        0
    }

    pub(crate) fn txn_setWlsThirdPartitionInfo(&self, a0: &str) -> i32 {
        self.lock_state().wls_third_partition_info = nodes::parse_strict_i32(a0).unwrap_or(0);
        0
    }

    pub(crate) fn txn_getUIsohValue(&self) -> i32 {
        let mut soh = Self::read_int_path(a52s::BATTERY_FG_ASOC);
        if soh <= 0 || soh > 100 || nodes::is_error(soh) {
            let cached = self.lock_state().ui_soh_value;
            soh = if (1..=100).contains(&cached) { cached } else { 100 };
        }
        soh
    }

    pub(crate) fn txn_updateUiSohToPartion(&self) -> i32 {
        0
    }

    pub(crate) fn txn_setUisohDebugInfo(&self, a0: &str) -> i32 {
        self.lock_state().uisoh_debug_info = a0.to_string();
        0
    }

    pub(crate) fn txn_getUisohDebugParameterInfo(&self) -> String {
        let v = self.lock_state().uisoh_debug_info.clone();
        let mut out = String::new();
        Self::append_string(&mut out, "uisoh_debug_info", &v);
        out
    }

    pub(crate) fn txn_healthd_update_ui_soc_decimal(&self) -> String {
        let mut capacity = Self::read_int_path(a52s::BATTERY_CAPACITY);
        if capacity < 0 || capacity > 100 || nodes::is_error(capacity) {
            capacity = 50;
        }
        let raw_soc = Self::read_int_path(a52s::BATTERY_RAW_SOC);
        let status = Self::read_string_path(a52s::BATTERY_STATUS);
        let charging = status == "Charging" && Self::is_power_online();

        if !charging || capacity >= 100 || nodes::is_error(raw_soc) || !(0..=10000).contains(&raw_soc)
        {
            let val = capacity * 100;
            return format!("{val},{val}");
        }
        let lo = capacity * 100;
        let hi = lo + 99;
        let clamped = raw_soc.clamp(lo, hi);
        let next = (clamped + 1).min(hi);
        format!("{clamped},{next}")
    }

    pub(crate) fn txn_getChargerControl(&self) -> String {
        use std::io::Read;
        let mut file = match std::fs::File::open("/dev/oplus_chg") {
            Ok(f) => f,
            Err(_) => return String::new(),
        };
        let mut buf = [0u8; 256];
        let n = match file.read(&mut buf[..255]) {
            Ok(n) => n,
            Err(_) => return String::new(),
        };
        String::from_utf8_lossy(&buf[..n.min(255)]).into_owned()
    }

    pub(crate) fn txn_setChargerControl(&self, a0: &str) -> i32 {
        if a0.is_empty() || a0.len() > 16 {
            return -1;
        }
        use std::io::Write;
        let mut file = match std::fs::OpenOptions::new().write(true).open("/dev/oplus_chg") {
            Ok(f) => f,
            Err(_) => return constants::K_READ_ERROR,
        };
        match file.write(a0.as_bytes()) {
            Ok(n) => n as i32,
            Err(_) => constants::K_WRITE_ERROR,
        }
    }

    pub(crate) fn txn_nightstandby(&self, a0: i32) -> i32 {
        let payload = format!("{a0}\0");
        let opened = std::fs::OpenOptions::new()
            .write(true)
            .open("/sys/class/power_supply/battery/soc_ajust")
            .ok()
            .or_else(|| {
                std::fs::OpenOptions::new()
                    .write(true)
                    .open("/sys/class/oplus_chg/battery/soc_ajust")
                    .ok()
            });
        use std::io::Write;
        let mut file = match opened {
            Some(f) => f,
            None => return constants::K_READ_ERROR,
        };
        match file.write(payload.as_bytes()) {
            Ok(n) => n as i32,
            Err(_) => constants::K_WRITE_ERROR,
        }
    }

    fn build_update_json(&self) -> String {
        let watts = self.fast_charge_watts();
        let pps_charging = self.getBattPPSChgIng();
        let inputs = UpdateInputs {
            battery_rm: nodes::clamp0(self.txn_getPsyBatteryRm()),
            otg_online: self.txn_getPsyOtgOnline(),
            usb_status: self.txn_getPsyUsbStatus(),
            pps_charging,
            pps_charge_power: if pps_charging > 0 { watts } else { 0 },
            fast_charge: self.fast_charge_fast(),
            bms_status: self.txn_getBmsHeatingStatus(),
            ui_icon_type: self.external_charge_technology(),
            ui_power: watts,
            cpa_power: watts,
            is_support_speed_charge: i32::from(watts > 0),
            bypass_chg_status: Self::bypass_charge_status(),
            charge_time_remaining: Self::read_charge_time_remaining_minutes(),
            battery_fcc: nodes::clamp0(self.txn_getPsyBatteryFcc()),
        };
        json_config::build_update_json(&inputs)
    }

    pub(crate) fn txn_getChgConfig_with_version(
        &self,
        a0: i32,
        a1: &str,
        a2: i32,
        interface_version: i32,
    ) -> String {
        match ChgFuncFlag::from_wire(a0) {
            ChgFuncFlag::GET_CHARGER_INFO | ChgFuncFlag::GET_UPDATE => {
                self.fast_charge_refresh_if_stale();
                self.build_update_json()
            }
            ChgFuncFlag::GET_HANDSHAKE => {
                json_config::handshake_response(a1, a2, interface_version).to_string()
            }
            ChgFuncFlag::GET_UI_CHG_ICON_TYPE => {
                self.fast_charge_refresh_if_stale();
                self.external_charge_technology().to_string()
            }
            ChgFuncFlag::GET_UI_POWER_VALUE
            | ChgFuncFlag::GET_ADAPTER_POWER_VALUE
            | ChgFuncFlag::GET_CPA_POWER_VALUE => {
                self.fast_charge_refresh_if_stale();
                self.fast_charge_watts().to_string()
            }
            ChgFuncFlag::GET_DEVICE_POWER_VALUE => constants::K_DEVICE_MAX_WATTS.to_string(),
            ChgFuncFlag::IS_SUPPORT_SINGLE_HYPER_SPEED => {
                self.fast_charge_refresh_if_stale();
                self.fast_charge_fast().to_string()
            }
            ChgFuncFlag::GET_BATT_UI_CYCLE_COUNT => self.getPsyBatteryCC().max(0).to_string(),
            ChgFuncFlag::GET_BATTERY_TYPE => {
                let t = Self::read_string_path(a52s::BATTERY_TECHNOLOGY);
                if t.is_empty() { "Li-ion".to_string() } else { t }
            }
            ChgFuncFlag::BYPASS_STATUS | ChgFuncFlag::BYPASS_SUPPORT => {
                if a2 == 1 {
                    Self::bypass_charge_status().to_string()
                } else if Self::bypass_charge_supported() {
                    "3".to_string()
                } else {
                    "0".to_string()
                }
            }
            ChgFuncFlag::GET_WLS_POWERBANK_INFO => String::new(),
            _ => "0".to_string(),
        }
    }

    pub(crate) fn txn_setChgConfig(&self, a0: i32, a1: &str, _a2: i32) -> i32 {
        self.lock_state().chg_config.insert(a0, a1.to_string());
        match a0 {
            24 | 25 => {
                let mut target = 0;
                let sw = bypass::parse_game_toggle(a1, &mut target);
                if sw >= 0 {
                    {
                        let mut st = self.lock_state();
                        st.bypass.game_switch = sw;
                        st.bypass.game_target_percent = target;
                    }
                    self.apply_bypass_policy(true);
                    self.wake_monitor();
                }
            }
            5 | 14 => {
                let mut st = -1;
                let mut percent = 0;
                bypass::parse_up_limit(a1, &mut st, &mut percent);
                {
                    let mut guard = self.lock_state();
                    if st >= 0 {
                        guard.bypass.up_limit_enabled = st;
                    }
                    if percent > 0 {
                        guard.bypass.up_limit_percent = percent;
                    }
                }
                self.apply_bypass_policy(false);
                self.wake_monitor();
            }
            _ => {}
        }
        0
    }

    pub(crate) fn txn_setUsbEyeDiagram(&self, a0: i32, a1: &str, _a2: bool) -> i32 {
        self.lock_state().usb_eye_diagram.insert(a0, a1.to_string());
        0
    }

    pub(crate) fn txn_getUsbCurrentEyeDiagram(&self, a0: i32) -> String {
        self.lock_state()
            .usb_eye_diagram
            .get(&a0)
            .cloned()
            .unwrap_or_default()
    }

    // --- ColorOS 17 V12 New Methods (Transactions 131-134) ----------------

    pub(crate) fn txn_queryRgcpHboostInfo(&self) -> String {
        let vbat_uv = Self::read_int_path(a52s::BATTERY_VOLTAGE_NOW);
        let vbat_mv = if !nodes::is_error(vbat_uv) && vbat_uv > 0 {
            vbat_uv / 1000
        } else {
            0
        };
        let mut out = String::new();
        Self::append_int(&mut out, "boost_ic_type", -1);
        Self::append_int(&mut out, "boost_vph_power", vbat_mv);
        Self::append_int(&mut out, "boost_deviceid", -1);
        Self::append_int(&mut out, "boost_vbat", vbat_mv);
        Self::append_int(&mut out, "boost_cv", 0);
        out
    }

    pub(crate) fn txn_setCV(&self, cv_value: i32, _flag: i32) -> String {
        if !(2500..=5000).contains(&cv_value) {
            return "FAIL".to_string();
        }
        if Self::write_string_path("/sys/class/oplus_chg/common/boost_cv", &cv_value.to_string()) {
            "OK".to_string()
        } else {
            "FAIL".to_string()
        }
    }

    pub(crate) fn txn_getDeepSleepClustersSleepWake(&self) -> String {
        String::new()
    }

    pub(crate) fn txn_getPowerbankInfo(&self, msg_type: &str, callname: i32) -> String {
        if msg_type.is_empty() || (callname != 1 && callname != 2) {
            return "-1".to_string();
        }
        if msg_type == "update" {
            let ok = Self::write_string_path(
                "/sys/class/oplus_chg/common/powerbank_update_action",
                &callname.to_string(),
            );
            return if ok { "0" } else { "-1" }.to_string();
        }
        let path = match msg_type {
            "fixed" => "/sys/class/oplus_chg/common/powerbank_fixed_msg",
            "dynamic" => "/sys/class/oplus_chg/common/powerbank_dynamic_msg",
            "abnormal" => "/sys/class/oplus_chg/common/powerbank_abnormal_msg",
            _ => return "-1".to_string(),
        };
        let val = Self::read_string_path(path);
        if val.is_empty() { "-1".to_string() } else { val }
    }

    // --- test kit ---------------------------------------------------------

    pub(crate) fn txn_testKitGetFeatureNum(&self) -> i32 {
        let kit = KernelTest::new();
        match kit.feature_num() {
            Some(n) => n as i32,
            None => -1,
        }
    }

    pub(crate) fn txn_testKitGetFeatureList(&self) -> String {
        let kit = KernelTest::new();
        kit.feature_list().unwrap_or_default()
    }

    pub(crate) fn txn_testKitGetFeatureName(&self, a0: i32) -> String {
        let kit = KernelTest::new();
        kit.name(a0 as u32).unwrap_or_default()
    }

    pub(crate) fn txn_testKitFeatureTest(&self, a0: i32) -> TestKitResult {
        let kit = KernelTest::new();
        let (rc, result) = kit.run_test(a0 as u32);
        TestKitResult {
            ret: rc,
            str: result.unwrap_or_default(),
        }
    }

    // --- diagnostic dumps -------------------------------------------------

    pub(crate) fn txn_queryChargeInfo(&self) -> String {
        self.fast_charge_refresh_if_stale();
        let mut out = String::new();
        let pps_ing = self.getBattPPSChgIng();
        let watts = self.fast_charge_watts();
        Self::append_int(&mut out, "bcc_exp_status", self.lock_state().bcc_exp_status);
        Self::append_int(&mut out, "battery_capacity", nodes::clamp0(Self::read_int_path(a52s::BATTERY_CAPACITY)));
        Self::append_int(&mut out, "battery_voltage_now", nodes::clamp0(Self::read_int_path(a52s::BATTERY_VOLTAGE_NOW)));
        Self::append_int(&mut out, "battery_voltage_min", nodes::clamp0(Self::read_int_path(a52s::BATTERY_INBAT_VOLTAGE)) * 1000);
        Self::append_int(&mut out, "battery_temp", nodes::clamp0(Self::read_int_path(a52s::BATTERY_TEMP)));
        Self::append_int(&mut out, "battery_current_now", nodes::clamp0(Self::read_int_path(a52s::BATTERY_CURRENT_NOW)));
        Self::append_int(&mut out, "battery_charge_now", nodes::clamp0(Self::read_int_path(a52s::BATTERY_CHARGE_NOW)));
        Self::append_int(&mut out, "battery_sub_current", nodes::clamp0(Self::read_int_path(a52s::BATTERY_CURRENT_AVG)));
        Self::append_int(&mut out, "usb_fast_chg_type", self.fast_charge_type() as i32);
        Self::append_int(&mut out, "battery_voocchg_ing", self.txn_getBattVoocChgIng());
        Self::append_int(&mut out, "battery_ppschg_ing", pps_ing);
        Self::append_int(&mut out, "battery_ppschg_power", if pps_ing > 0 { watts } else { 0 });
        Self::append_int(&mut out, "usb_input_current_now", self.getPsyInputCurrent());
        Self::append_int(&mut out, "battery_short_ic_otp_status", 0);
        Self::append_int(&mut out, "battery_authenticate", self.getBattAuthenticate());
        Self::append_int(&mut out, "battery_charge_technology", self.external_charge_technology());
        Self::append_int(&mut out, "battery_uisoh", self.txn_getUIsohValue());
        Self::append_int(&mut out, "parallel_chg_mos_status", 0);
        Self::append_int(&mut out, "wireless_current_now", 0);
        Self::append_string(&mut out, "wireless_rx_version", "");
        Self::append_string(&mut out, "wireless_tx_version", "");
        Self::append_int(&mut out, "wireless_idt_adc_test", 0);
        Self::append_string(&mut out, "wireless_real_type", "");
        Self::append_int(&mut out, "wireless_charge_pump_en", 0);
        Self::append_string(&mut out, "wireless_deviated", "");
        Self::append_string(&mut out, "battery_status", &Self::read_string_path(a52s::BATTERY_STATUS));
        Self::append_string(&mut out, "wireless_voltage_now", "0");
        Self::append_string(&mut out, "battery_type_str", &Self::read_string_path(a52s::BATTERY_TECHNOLOGY));
        Self::append_int(&mut out, "fast_charge", self.fast_charge_fast());
        Self::append_int(&mut out, "charge_technology", self.fast_charge_type() as i32);
        Self::append_int(&mut out, "chg_power_watts", watts);
        Self::append_int(&mut out, "pump_express", i32::from(self.fast_charge_pump()));
        out
    }

    pub(crate) fn txn_queryWlsPencilInfo(&self) -> String {
        let mut out = String::new();
        Self::append_string(&mut out, "ble_mac_addr", "");
        Self::append_int(&mut out, "ping_time", 0);
        Self::append_int(&mut out, "tx_status", 0);
        Self::append_int(&mut out, "tx_current", 0);
        Self::append_int(&mut out, "tx_voltage", 0);
        Self::append_string(&mut out, "fw_version", "");
        Self::append_int(&mut out, "wireless_ic_id", 0);
        out
    }

    pub(crate) fn txn_getBccCsvData(&self) -> String {
        let mut out = String::new();
        let cap = nodes::clamp0(Self::read_int_path(a52s::BATTERY_CAPACITY));
        Self::append_int(&mut out, "cool_down", self.getChargerCoolDown());
        Self::append_int(&mut out, "chip_soc", cap);
        Self::append_int(&mut out, "capacity", cap);
        Self::append_string(&mut out, "status", &Self::read_string_path(a52s::BATTERY_STATUS));
        out
    }

    // --- hand-written A52s accessors --------------------------------------

    pub(crate) fn txn_getChargerIdVolt(&self) -> i32 {
        if nodes::clamp0(Self::read_int_path(a52s::BATTERY_DIRECT_CHARGING_STATUS)) > 0 {
            let vbus = Self::read_int_path(a52s::BATTERY_DC_VBUS);
            if !nodes::is_error(vbus) && vbus > 0 {
                return vbus * 1000;
            }
        }
        if let Some(iv) = nodes::read_voter_value("IV") {
            if iv > 0 {
                return iv * 1000;
            }
        }
        0
    }

    pub(crate) fn txn_getBattPPSChgPower(&self) -> i32 {
        self.fast_charge_refresh_if_stale();
        self.fast_charge_watts()
    }

    pub(crate) fn txn_getPsyBatteryFcc(&self) -> i32 {
        let mut raw = nodes::read_node_int_single(a52s::BATTERY_CHARGE_FULL);
        if !nodes::is_error(raw) {
            raw /= 1000;
        }
        raw
    }

    pub(crate) fn txn_getPsyBatteryRm(&self) -> i32 {
        let mut raw = nodes::read_node_int_single(a52s::BATTERY_CHARGE_COUNTER);
        if !nodes::is_error(raw) {
            raw /= 1000;
        }
        raw
    }

    pub(crate) fn txn_getPsyOtgOnline(&self) -> i32 {
        let val = nodes::read_node_int(a52s::OTG_ONLINE, Some(a52s::SM5714_OTG_ONLINE));
        i32::from(nodes::clamp0(val) > 0)
    }

    pub(crate) fn txn_getPsyOtgSwitch(&self) -> i32 {
        if self.txn_getPsyOtgOnline() > 0 {
            1
        } else {
            OTG_SWITCH_STATE.load(Ordering::Relaxed)
        }
    }

    pub(crate) fn txn_getPsyUsbOnline(&self) -> i32 {
        nodes::clamp0(nodes::read_node_int_single(a52s::USB_ONLINE))
    }

    pub(crate) fn txn_getPsyUsbStatus(&self) -> i32 {
        let water = nodes::read_node_int_single(a52s::CCIC_WATER);
        i32::from(!nodes::is_error(water) && water > 0)
    }

    pub(crate) fn txn_setPsyMmiChgEn(&self, a0: &str) -> i32 {
        let enable = match a0 {
            "1" | "true" => 1,
            "0" | "false" => 0,
            _ => match nodes::parse_strict_i32(a0) {
                Some(v @ (0 | 1)) => v,
                _ => return -1,
            },
        };
        self.lock_state().mmi_charging_disabled = i32::from(enable == 0);
        self.apply_bypass_policy(true);
        self.wake_monitor();
        0
    }

    pub(crate) fn txn_setPsyOtgSwitch(&self, a0: &str) -> i32 {
        let parsed = match a0 {
            "1" | "true" => 1,
            "0" | "false" => 0,
            _ => match nodes::parse_strict_i32(a0) {
                Some(v @ (0 | 1)) => v,
                _ => return -1,
            },
        };
        let path = std::env::var("OPLUS_CHARGER_OTG_NODE")
            .ok()
            .filter(|v| !v.is_empty())
            .unwrap_or_else(|| a52s::BATTERY_OTG_CONTROL.to_string());
        let rc = nodes::write_node(&path, None, if parsed == 1 { "1" } else { "0" });
        if rc >= 0 {
            OTG_SWITCH_STATE.store(parsed, Ordering::Relaxed);
        }
        rc
    }
}
