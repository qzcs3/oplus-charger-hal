// fastcharge.rs - Samsung Galaxy A52s 5G (SM7325) fast-charge classification.
//
//   >= 25 W -> SuperVOOC (SVOOC, id 2 — 25W PPS PCA9468 Super Fast Charging)
//   >= 15 W -> VOOC      (VOOC,  id 1 — 15W AFC / QC / 9V PD Fast Charging)
//   <  15 W -> UNKNOWN   (id 0 — standard 5V USB / TA)

use std::time::Instant;

use crate::constants::{self, a52s, ChargeTechnology, K_READ_ERROR};
use crate::nodes;

fn report_watts(watts: i32) -> i32 {
    if watts <= 0 || watts == constants::K_READ_ERROR || watts == constants::K_IO_ERROR {
        return 0;
    }
    if watts < constants::K_MIN_REPORT_WATTS {
        return 0;
    }
    watts
}

fn is_samsung_super_fast_type(t: &str) -> bool {
    t.contains("APDO") || t.contains("PPS") || t.contains("DC") || t.contains("FPDO_DC")
}

pub(crate) fn is_samsung_hv_fast_type(t: &str) -> bool {
    if t == "HV_ERR" {
        return false;
    }
    matches!(
        t,
        "AFC" | "QC20" | "QC30" | "PD" | "PDIC" | "PD_HIGH" | "HV_MAINS" | "HV_PREPARE_MAINS"
    ) || t.starts_with("HV_")
}

#[derive(Debug, Clone, Copy, Default, PartialEq, Eq)]
pub struct FastChargeState {
    pub fast_chg_type: i32,
    pub fast_charge: i32,
    pub watts: i32,
    pub pump_engaged: bool,
    pub valid: bool,
    pub from_oplus_driver: bool,
}

pub struct FastChargeDetector {
    oplus_charge_technology: String,
    oplus_fast_charge: String,
    oplus_ppschg_power: String,
    power_supply_charge_technology: String,
    power_supply_fast_charge: String,
    pump_express: Option<String>,
    adapter_capacity: Option<String>,
    hv_charger_status: String,
    direct_charging_status: String,
    charging_type: String,
    check_oplus_driver: bool,
    has_fixture_override: bool,
    state: FastChargeState,
    last_refresh: Option<Instant>,
}

fn env_or(env: &str, fallback: &str) -> String {
    std::env::var(env)
        .ok()
        .filter(|v| !v.is_empty())
        .unwrap_or_else(|| fallback.to_string())
}

fn env_opt(env: &str) -> Option<String> {
    std::env::var(env).ok().filter(|v| !v.is_empty())
}

fn read_int_node(path: &str) -> Option<i32> {
    let v = nodes::read_int_path(path);
    if v == K_READ_ERROR || v == constants::K_IO_ERROR {
        None
    } else {
        Some(v)
    }
}

fn read_string_node(path: &str) -> Option<String> {
    let s = nodes::read_string_path(path);
    if s.is_empty() {
        None
    } else {
        Some(s)
    }
}

impl Default for FastChargeDetector {
    fn default() -> Self {
        Self::new()
    }
}

impl FastChargeDetector {
    pub fn new() -> Self {
        let oplus_charge_technology = env_or(
            "OPLUS_CHARGER_TECH_NODE",
            "/sys/class/oplus_chg/battery/charge_technology",
        );
        let power_supply_charge_technology =
            "/sys/class/power_supply/battery/charge_technology".to_string();
        let pump_express = env_opt("OPLUS_CHARGER_PUMP_NODE");
        let adapter_capacity = env_opt("OPLUS_CHARGER_CAPACITY_NODE");
        let check_oplus_driver = env_opt("OPLUS_CHARGER_TECH_NODE").is_some()
            || nodes::node_exists(&oplus_charge_technology)
            || nodes::node_exists(&power_supply_charge_technology);
        let has_fixture_override = adapter_capacity.is_some()
            || pump_express.is_some()
            || env_opt("OPLUS_CHARGER_HV_STATUS_NODE").is_some()
            || env_opt("OPLUS_CHARGER_DC_STATUS_NODE").is_some()
            || env_opt("OPLUS_CHARGER_CHG_TYPE_NODE").is_some();

        Self {
            oplus_charge_technology,
            oplus_fast_charge: env_or(
                "OPLUS_CHARGER_FAST_NODE",
                "/sys/class/oplus_chg/battery/fast_charge",
            ),
            oplus_ppschg_power: "/sys/class/oplus_chg/battery/ppschg_power".to_string(),
            power_supply_charge_technology,
            power_supply_fast_charge: "/sys/class/power_supply/battery/fast_charge".to_string(),
            pump_express,
            adapter_capacity,
            hv_charger_status: env_or(
                "OPLUS_CHARGER_HV_STATUS_NODE",
                a52s::BATTERY_HV_CHARGER_STATUS,
            ),
            direct_charging_status: env_or(
                "OPLUS_CHARGER_DC_STATUS_NODE",
                a52s::BATTERY_DIRECT_CHARGING_STATUS,
            ),
            charging_type: env_or("OPLUS_CHARGER_CHG_TYPE_NODE", a52s::BATTERY_CHARGING_TYPE),
            check_oplus_driver,
            has_fixture_override,
            state: FastChargeState::default(),
            last_refresh: None,
        }
        .tap_refresh()
    }

    fn tap_refresh(mut self) -> Self {
        self.refresh();
        self
    }

    pub fn classify_watts(watts: i32) -> ChargeTechnology {
        if watts >= constants::K_SUPER_VOOC_WATTS {
            ChargeTechnology::Svooc
        } else if watts >= constants::K_FAST_CHARGE_WATTS {
            ChargeTechnology::Vooc
        } else {
            ChargeTechnology::Unknown
        }
    }

    fn read_oplus_driver(&self) -> Option<FastChargeState> {
        let tech = read_string_node(&self.oplus_charge_technology)
            .or_else(|| read_string_node(&self.power_supply_charge_technology))?;
        let fast_charge = read_int_node(&self.oplus_fast_charge)
            .or_else(|| read_int_node(&self.power_supply_fast_charge))?;
        let watts = read_int_node(&self.oplus_ppschg_power).unwrap_or(0);
        let ty = constants::technology_from_name(&tech);
        if ty == ChargeTechnology::Unknown {
            return None;
        }
        Some(FastChargeState {
            fast_chg_type: ty as i32,
            fast_charge,
            watts: report_watts(watts),
            pump_engaged: fast_charge != 0,
            valid: true,
            from_oplus_driver: true,
        })
    }

    fn read_fixture_watts(&self) -> Option<FastChargeState> {
        let cap_path = self.adapter_capacity.as_deref()?;
        let watts = read_int_node(cap_path)?;
        let pump = self
            .pump_express
            .as_deref()
            .and_then(read_int_node)
            .unwrap_or(0);
        let ty = Self::classify_watts(watts);
        let fast = i32::from(ty == ChargeTechnology::Vooc || ty == ChargeTechnology::Svooc);
        Some(FastChargeState {
            fast_chg_type: ty as i32,
            fast_charge: fast,
            watts: report_watts(watts),
            pump_engaged: pump != 0,
            valid: true,
            from_oplus_driver: false,
        })
    }

    fn read_samsung_charger(&self) -> FastChargeState {
        let mut state = FastChargeState::default();
        let ac = read_int_node(a52s::AC_ONLINE);
        let usb = read_int_node(a52s::USB_ONLINE);
        let wls = read_int_node(a52s::WIRELESS_ONLINE);
        let have_online = ac.is_some() || usb.is_some() || wls.is_some();
        let any_online = ac.unwrap_or(0) > 0 || usb.unwrap_or(0) > 0 || wls.unwrap_or(0) > 0;
        let status = read_string_node(a52s::BATTERY_STATUS).unwrap_or_default();

        if (have_online && !any_online) || status == "Discharging" || status == "Not charging" {
            state.valid = true;
            return state;
        }

        // Short-circuit silent direct_charging_status first, then hv_charger_status,
        // and only read charging_type when neither already classified fast charge.
        let dc_status = read_int_node(&self.direct_charging_status).unwrap_or(0);
        let (watts, pump) = if dc_status > 0 {
            (constants::K_SUPER_VOOC_WATTS, true)
        } else {
            let hv_status = read_int_node(&self.hv_charger_status).unwrap_or(0);
            if hv_status >= 2 {
                (constants::K_SUPER_VOOC_WATTS, true)
            } else if hv_status == 1 {
                (constants::K_FAST_CHARGE_WATTS, false)
            } else {
                let chg_type = read_string_node(&self.charging_type)
                    .or_else(|| read_string_node(a52s::BATTERY_CHG_TYPE))
                    .unwrap_or_default();
                if is_samsung_super_fast_type(&chg_type) {
                    (constants::K_SUPER_VOOC_WATTS, true)
                } else if is_samsung_hv_fast_type(&chg_type) {
                    (constants::K_FAST_CHARGE_WATTS, false)
                } else {
                    (0, false)
                }
            }
        };

        state.pump_engaged = pump;
        state.watts = report_watts(watts);
        let ty = Self::classify_watts(watts);
        state.fast_chg_type = ty as i32;
        state.fast_charge =
            i32::from(ty == ChargeTechnology::Vooc || ty == ChargeTechnology::Svooc);
        state.from_oplus_driver = false;
        state.valid = true;
        state
    }

    pub fn refresh(&mut self) {
        let next = if self.check_oplus_driver {
            self.read_oplus_driver()
        } else {
            None
        }
        .or_else(|| self.read_fixture_watts())
        .unwrap_or_else(|| self.read_samsung_charger());
        self.state = next;
        self.last_refresh = Some(Instant::now());
    }

    pub fn refresh_if_stale(&mut self, max_age_ms: u64) {
        if self.has_fixture_override || self.check_oplus_driver || max_age_ms == 0 {
            self.refresh();
            return;
        }
        if self.state.valid {
            if let Some(last) = self.last_refresh {
                if (last.elapsed().as_millis() as u64) < max_age_ms {
                    return;
                }
            }
        }
        self.refresh();
    }

    pub fn get_fast_charge(&self) -> i32 {
        self.state.fast_charge
    }

    pub fn get_fast_chg_type(&self) -> ChargeTechnology {
        ChargeTechnology::from_id(self.state.fast_chg_type)
    }

    pub fn get_charge_technology(&self) -> ChargeTechnology {
        self.get_fast_chg_type()
    }

    pub fn get_power_watts(&self) -> i32 {
        self.state.watts
    }

    pub fn is_pump_engaged(&self) -> bool {
        self.state.pump_engaged
    }

    pub fn state(&self) -> FastChargeState {
        self.state
    }
}
