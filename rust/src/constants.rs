// constants.rs - ColorOS 17 V12 & Samsung Galaxy A52s 5G (SM7325) constants.
//
// 134 AIDL methods (transactions 1..134 + reserved 0xFFFFFE / 0xFFFFFF).

pub const K_READ_ERROR: i32 = i32::MIN; // 0x80000000
pub const K_IO_ERROR: i32 = i32::MIN + 2; // 0x80000002
pub const K_PARSE_ERROR: i32 = i32::MIN; // 0x80000000
pub const K_WRITE_ERROR: i32 = 0x8000_0003u32 as i32; // write() returned < 0

// Samsung Galaxy A52s 5G (SM7325): 15W AFC/QC/PD Fast Charging, 25W PPS Direct Charging.
pub const K_FAST_CHARGE_WATTS: i32 = 15;
pub const K_SUPER_VOOC_WATTS: i32 = 25;
pub const K_MIN_REPORT_WATTS: i32 = 15;
pub const K_DEVICE_MAX_WATTS: i32 = 25;

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ChargeTechnology {
    Unknown = 0,
    Vooc = 1,
    Svooc = 2,
    Pd = 3,
    Qc = 4,
    Pps = 5,
    Ufcs = 6,
}

impl ChargeTechnology {
    pub fn from_id(id: i32) -> Self {
        match id {
            1 => Self::Vooc,
            2 => Self::Svooc,
            3 => Self::Pd,
            4 => Self::Qc,
            5 => Self::Pps,
            6 => Self::Ufcs,
            _ => Self::Unknown,
        }
    }
}

pub const TECH_NAMES: [&str; 7] = ["UNKNOWN", "VOOC", "SVOOC", "PD", "QC", "PPS", "UFCS"];

pub fn technology_name(id: i32) -> &'static str {
    let idx = if (0..7).contains(&id) { id as usize } else { 0 };
    TECH_NAMES[idx]
}

pub fn technology_from_name(name: &str) -> ChargeTechnology {
    for (i, n) in TECH_NAMES.iter().enumerate().skip(1) {
        if name == *n {
            return ChargeTechnology::from_id(i as i32);
        }
    }
    ChargeTechnology::Unknown
}

pub fn to_external_charge_technology(internal: ChargeTechnology) -> i32 {
    match internal {
        ChargeTechnology::Svooc => 3,
        ChargeTechnology::Vooc => 2,
        ChargeTechnology::Pd
        | ChargeTechnology::Qc
        | ChargeTechnology::Pps
        | ChargeTechnology::Ufcs => 1,
        ChargeTechnology::Unknown => 0,
    }
}

// Verified Samsung Galaxy A52s 5G (SM7325, 5.4.302-NovaKernel) sysfs nodes.
pub mod a52s {
    pub const BATTERY_CAPACITY: &str = "/sys/class/power_supply/battery/capacity";
    pub const BATTERY_RAW_SOC: &str = "/sys/class/power_supply/battery/batt_read_raw_soc";
    pub const BATTERY_STATUS: &str = "/sys/class/power_supply/battery/status";
    pub const BATTERY_VOLTAGE_NOW: &str = "/sys/class/power_supply/battery/voltage_now";
    pub const BATTERY_INBAT_VOLTAGE: &str = "/sys/class/power_supply/battery/batt_inbat_voltage";
    pub const BATTERY_CURRENT_NOW: &str = "/sys/class/power_supply/battery/current_now";
    pub const BATTERY_CURRENT_AVG: &str = "/sys/class/power_supply/battery/current_avg";
    pub const BATTERY_TEMP: &str = "/sys/class/power_supply/battery/temp";
    pub const BATTERY_CHARGE_FULL: &str = "/sys/class/power_supply/battery/charge_full";
    pub const BATTERY_CHARGE_COUNTER: &str = "/sys/class/power_supply/battery/charge_counter";
    pub const BATTERY_CHARGE_NOW: &str = "/sys/class/power_supply/battery/charge_now";
    pub const BATTERY_CYCLE: &str = "/sys/class/power_supply/battery/battery_cycle";
    pub const BATTERY_FG_CYCLE: &str = "/sys/class/power_supply/battery/fg_cycle";
    pub const BATTERY_FG_ASOC: &str = "/sys/class/power_supply/battery/fg_asoc";
    pub const BATTERY_TECHNOLOGY: &str = "/sys/class/power_supply/battery/technology";
    pub const BATTERY_ID: &str = "/sys/class/power_supply/battery/batt_battery_id";
    pub const BATTERY_CHARGER_IC_NAME: &str = "/sys/class/power_supply/battery/charger_ic_name";
    pub const BATTERY_TIME_TO_FULL_NOW: &str = "/sys/class/power_supply/battery/time_to_full_now";
    pub const BATTERY_CHARGING_TYPE: &str = "/sys/class/power_supply/battery/charging_type";
    pub const BATTERY_CHG_TYPE: &str = "/sys/class/power_supply/battery/chg_type";
    pub const BATTERY_HV_CHARGER_STATUS: &str = "/sys/class/power_supply/battery/hv_charger_status";
    pub const BATTERY_DIRECT_CHARGING_STATUS: &str =
        "/sys/class/power_supply/battery/direct_charging_status";
    pub const BATTERY_DIRECT_CHARGING_IIN: &str =
        "/sys/class/power_supply/battery/direct_charging_iin";
    pub const BATTERY_DC_VBUS: &str = "/sys/class/power_supply/battery/dc_vbus";
    pub const BATTERY_VOTER_STATUS: &str = "/sys/class/power_supply/battery/voter_status";
    pub const BATTERY_SLATE_MODE: &str = "/sys/class/power_supply/battery/batt_slate_mode";
    pub const BATTERY_PASS_THROUGH: &str = "/sys/class/power_supply/battery/pass_through";
    pub const BATTERY_SIOP_LEVEL: &str = "/sys/class/power_supply/battery/siop_level";
    pub const BATTERY_OTG_CONTROL: &str = "/sys/class/power_supply/battery/charge_otg_control";
    pub const BATTERY_SHIP_MODE: &str = "/sys/class/power_supply/battery/batt_shipmode_test";

    pub const AC_ONLINE: &str = "/sys/class/power_supply/ac/online";
    pub const USB_ONLINE: &str = "/sys/class/power_supply/usb/online";
    pub const OTG_ONLINE: &str = "/sys/class/power_supply/otg/online";
    pub const SM5714_OTG_ONLINE: &str = "/sys/class/power_supply/sm5714-otg/online";
    pub const WIRELESS_ONLINE: &str = "/sys/class/power_supply/wireless/online";

    pub const CCIC_WATER: &str = "/sys/class/sec/ccic/water";
    pub const CCIC_STATE: &str = "/sys/class/sec/ccic/state";

    pub const BYPASS_PROP: &str = "persist.vendor.oplus.charger.bypass_state";
}

pub const TEST_KIT_DEVICE: &str = "/dev/chg_test_kit";
pub const IOCTL_GET_NAME: u32 = 0x4004f601;
pub const IOCTL_GET_FEATURE_LIST: u32 = 0x9000f604;
pub const IOCTL_GET_FEATURE_NUM: u32 = 0x8004f605;
pub const IOCTL_RUN_TEST: u32 = 0x9000f606;

pub const K_DECIMAL_TARGETS: [i32; 32] = [
    5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55, 60, 63, 66, 69, 72, 75, 78, 80, 82, 84, 86, 88, 90,
    91, 92, 93, 94, 95, 96, 97, 98,
];
pub const K_NUM_DECIMAL_TARGETS: usize = 32;

pub const LOG_TAG: &str = "vendor.oplus.hardware.charger-V12-service";
pub const SERVICE_NAME: &str = "vendor.oplus.hardware.charger.ICharger";
