// accessors.rs - node-backed ICharger accessors adapted for Samsung Galaxy
// A52s 5G (SM7325 / SM5714 + PCA9468) and ColorOS 17 AIDL V12.
#![allow(non_snake_case)]
#![allow(unused_variables)]

use crate::charger::Charger;
use crate::constants::a52s;
use crate::nodes::{
    clamp0, is_error, parse_strict_i32, read_int_pair_probed, read_int_probed, read_node_int,
    read_node_int_single, read_node_str, read_node_str_single, read_voter_value, write_node,
    write_node_probed,
};

fn read_a52s_cycle_count() -> i32 {
    let cc = read_node_int_single(a52s::BATTERY_CYCLE);
    if !is_error(cc) && cc >= 0 {
        return cc;
    }
    let fg = read_node_int_single(a52s::BATTERY_FG_CYCLE);
    if !is_error(fg) && fg >= 0 {
        return fg;
    }
    0
}

impl Charger {
    pub fn VolDividerIcWorkModeSet(&self, a0: &str) -> i32 {
        write_node_probed(
            "/proc/da9313/work_mode",
            Some("/proc/oplus_charge_pump/work_mode"),
            a0,
        )
    }

    pub fn getAcType(&self) -> i32 {
        let t = read_node_str(a52s::BATTERY_CHARGING_TYPE, Some(a52s::BATTERY_CHG_TYPE));
        match t.as_str() {
            "USB" | "USB_CDP" => 1,
            "TA" | "AFC" | "QC20" | "QC30" => 2,
            s if s.starts_with("PD") || s.starts_with("HV_") => 2,
            _ => 0,
        }
    }

    pub fn getBattAuthenticate(&self) -> i32 {
        let v = read_int_pair_probed(
            "/sys/class/power_supply/battery/authenticate",
            Some("/sys/class/oplus_chg/battery/authenticate"),
        );
        if is_error(v) { 1 } else { v }
    }

    pub fn getBattPPSChgIng(&self) -> i32 {
        let v = read_node_int(
            "/sys/class/oplus_chg/battery/ppschg_ing",
            Some(a52s::BATTERY_DIRECT_CHARGING_STATUS),
        );
        i32::from(clamp0(v) > 0)
    }

    pub fn getBattParamNoplug(&self) -> String {
        read_node_str_single("/proc/batt_param_noplug")
    }

    pub fn getBattShortIcOtpStatus(&self) -> i32 {
        clamp0(read_node_int(
            "/sys/class/power_supply/battery/short_ic_otp_status",
            Some("/sys/class/oplus_chg/battery/short_ic_otp_status"),
        ))
    }

    pub fn getBattSubCurrent(&self) -> i32 {
        clamp0(read_node_int_single(a52s::BATTERY_CURRENT_AVG))
    }

    pub fn getBatteryVoltageNow(&self) -> i32 {
        read_node_int_single(a52s::BATTERY_VOLTAGE_NOW)
    }

    pub fn getChargerCoolDown(&self) -> i32 {
        let siop = read_node_int_single(a52s::BATTERY_SIOP_LEVEL);
        if is_error(siop) {
            0
        } else {
            (100 - siop.clamp(0, 100)) / 10
        }
    }

    pub fn getChargerCriticalLog(&self) -> i32 {
        clamp0(read_node_int_single("/proc/charger_critical_log"))
    }

    pub fn getChargerLog(&self) -> i32 {
        clamp0(read_node_int_single("/proc/charger_log"))
    }

    pub fn getDevinfoFastchg(&self) -> String {
        let s = read_node_str_single("/proc/devinfo/fastchg");
        if s.is_empty() {
            read_node_str_single(a52s::BATTERY_CHARGER_IC_NAME)
        } else {
            s
        }
    }

    pub fn getParallelChgMosTestResult(&self) -> i32 {
        clamp0(read_node_int_single(
            "/sys/class/oplus_chg/battery/parallel_chg_mos_test",
        ))
    }

    pub fn getPsyAcOnline(&self) -> i32 {
        clamp0(read_node_int_single(a52s::AC_ONLINE))
    }

    pub fn getPsyBatteryCC(&self) -> i32 {
        read_a52s_cycle_count()
    }

    pub fn getPsyBatteryCurrentNow(&self) -> i32 {
        read_node_int_single(a52s::BATTERY_CURRENT_NOW)
    }

    pub fn getPsyBatteryHmac(&self) -> i32 {
        read_int_probed("/proc/charger/hmac")
    }

    pub fn getPsyBatteryLevel(&self) -> i32 {
        read_node_int_single(a52s::BATTERY_CAPACITY)
    }

    pub fn getPsyBatteryNotify(&self) -> i32 {
        0
    }

    pub fn getPsyBatteryPchg(&self) -> i32 {
        read_a52s_cycle_count()
    }

    pub fn getPsyBatteryPchgResetCount(&self) -> i32 {
        0
    }

    pub fn getPsyBatteryShortFeature(&self) -> i32 {
        read_node_int(
            "/sys/class/power_supply/battery/short_c_hw_feature",
            Some("/sys/class/oplus_chg/battery/short_c_hw_feature"),
        )
    }

    pub fn getPsyBatteryShortStatus(&self) -> i32 {
        clamp0(read_node_int(
            "/sys/class/power_supply/battery/short_c_hw_status",
            Some("/sys/class/oplus_chg/battery/short_c_hw_status"),
        ))
    }

    pub fn getPsyBatteryStatus(&self) -> String {
        read_node_str_single(a52s::BATTERY_STATUS)
    }

    pub fn getPsyBatteryTemp(&self) -> i32 {
        read_node_int_single(a52s::BATTERY_TEMP)
    }

    pub fn getPsyInputCurrent(&self) -> i32 {
        if clamp0(read_node_int_single(a52s::BATTERY_DIRECT_CHARGING_STATUS)) > 0 {
            let iin = read_node_int_single(a52s::BATTERY_DIRECT_CHARGING_IIN);
            if !is_error(iin) && iin >= 0 {
                return iin;
            }
        }
        if let Some(icl) = read_voter_value("ICL") {
            if icl >= 0 {
                return icl;
            }
        }
        0
    }

    pub fn getPsyPcPortOnline(&self) -> i32 {
        clamp0(read_node_int_single("/sys/class/power_supply/pc_port/online"))
    }

    pub fn getPsyQGVbatDeviation(&self) -> i32 {
        clamp0(read_node_int_single("/proc/charger/qg_vbat_deviation"))
    }

    pub fn getPsyTypeOrientation(&self) -> i32 {
        clamp0(read_node_int(
            "/sys/class/power_supply/usb/typec_cc_orientation",
            Some(a52s::CCIC_STATE),
        ))
    }

    pub fn getPsyWirelessRX(&self) -> String {
        String::new()
    }

    pub fn getPsyWirelessRxVersion(&self) -> String {
        String::new()
    }

    pub fn getPsyWirelessTX(&self) -> String {
        String::new()
    }

    pub fn getPsyWirelessTxVersion(&self) -> String {
        String::new()
    }

    pub fn getQgVbatDeviation(&self) -> i32 {
        clamp0(read_node_int_single("/proc/charger/qg_vbat_deviation"))
    }

    pub fn getQuickModeGain(&self) -> String {
        String::new()
    }

    pub fn getReserveSocDebug(&self) -> String {
        read_node_str_single("/proc/charger/reserve_soc_debug")
    }

    pub fn getUsbInputCurrentNow(&self) -> i32 {
        self.getPsyInputCurrent()
    }

    pub fn getUsbPrimalType(&self) -> i32 {
        let t = read_node_str(a52s::BATTERY_CHARGING_TYPE, Some(a52s::BATTERY_CHG_TYPE));
        match t.as_str() {
            "USB" => 1,
            "USB_CDP" => 2,
            "TA" => 3,
            "AFC" | "QC20" | "QC30" => 4,
            s if s.starts_with("HV_") => 4,
            s if s.starts_with("PD") || s.contains("APDO") => 5,
            _ => 0,
        }
    }

    pub fn getWiredOtgOnline(&self) -> i32 {
        self.txn_getPsyOtgOnline()
    }

    pub fn getWirelessAdapterPower(&self) -> i32 {
        0
    }

    pub fn getWirelessCapacity(&self) -> i32 {
        0
    }

    pub fn getWirelessChargePumpEn(&self) -> i32 {
        0
    }

    pub fn getWirelessCurrentNow(&self) -> i32 {
        0
    }

    pub fn getWirelessDeviated(&self) -> String {
        String::new()
    }

    pub fn getWirelessOnline(&self) -> i32 {
        clamp0(read_node_int_single(a52s::WIRELESS_ONLINE))
    }

    pub fn getWirelessPenPresent(&self) -> i32 {
        0
    }

    pub fn getWirelessPtmcId(&self) -> i32 {
        0
    }

    pub fn getWirelessRXEnable(&self) -> i32 {
        0
    }

    pub fn getWirelessRealType(&self) -> i32 {
        0
    }

    pub fn getWirelessTXEnable(&self) -> String {
        "disable".to_string()
    }

    pub fn getWirelessUserSleepMode(&self) -> i32 {
        0
    }

    pub fn getWirelessVoltageNow(&self) -> i32 {
        0
    }

    pub fn setChargeEMMode(&self, a0: &str) -> i32 {
        write_node("/sys/class/power_supply/battery/em_mode", None, a0)
    }

    pub fn setChargerCoolDown(&self, a0: &str) -> i32 {
        let Some(level) = parse_strict_i32(a0) else {
            return -1;
        };
        if !(0..=100).contains(&level) {
            return -1;
        }
        let siop = if level <= 10 {
            (100 - level * 10).clamp(10, 100)
        } else {
            level.clamp(10, 100)
        };
        let path = std::env::var("OPLUS_CHARGER_SIOP_NODE")
            .ok()
            .filter(|v| !v.is_empty())
            .unwrap_or_else(|| a52s::BATTERY_SIOP_LEVEL.to_string());
        write_node(&path, None, &siop.to_string())
    }

    pub fn setChargerCriticalLog(&self, a0: &str) -> i32 {
        write_node_probed("/proc/charger_critical_log", None, a0)
    }

    pub fn setChargerCycle(&self, a0: &str) -> i32 {
        write_node_probed("/proc/charger_cycle", None, a0)
    }

    pub fn setChargerFactoryModeTest(&self, a0: &str) -> i32 {
        write_node_probed("/proc/charger/charger_factorymode_test", None, a0)
    }

    pub fn setChargerLog(&self, a0: &str) -> i32 {
        write_node_probed("/proc/charger_log", None, a0)
    }

    pub fn setFastchgFwUpdate(&self, a0: &str) -> i32 {
        write_node_probed("/proc/fastchg_fw_update", None, a0)
    }

    pub fn setReserveSocDebug(&self, a0: &str) -> i32 {
        write_node_probed("/proc/charger/reserve_soc_debug", None, a0)
    }

    pub fn setShipMode(&self, a0: &str) -> i32 {
        let Some(parsed) = parse_strict_i32(a0) else {
            return -1;
        };
        if parsed != 0 && parsed != 1 {
            return -1;
        }
        let path = std::env::var("OPLUS_CHARGER_SHIP_NODE")
            .ok()
            .filter(|v| !v.is_empty())
            .unwrap_or_else(|| a52s::BATTERY_SHIP_MODE.to_string());
        write_node(&path, None, &parsed.to_string())
    }

    pub fn setSmartChgMode(&self, a0: &str) -> i32 {
        let Some(mode) = parse_strict_i32(a0) else {
            return -1;
        };
        self.lock_state().smart_chg_mode = mode;
        0
    }

    pub fn setSmartCoolDown(&self, _a0: i32, _a1: i32, a2: &str) -> i32 {
        self.setChargerCoolDown(a2)
    }

    pub fn setTbattPwrOff(&self, a0: &str) -> i32 {
        write_node_probed("/proc/tbatt_pwroff", None, a0)
    }

    pub fn setUsbPrimalType(&self, a0: &str) -> i32 {
        write_node(
            "/sys/class/power_supply/usb/primal_type",
            Some("/sys/class/oplus_chg/usb/primal_type"),
            a0,
        )
    }

    pub fn setWirelessChargePumpEn(&self, a0: &str) -> i32 {
        write_node("/proc/wireless/charge_pump_en", None, a0)
    }

    pub fn setWirelessFtmMode(&self, a0: &str) -> i32 {
        write_node("/proc/wireless/ftm_mode", None, a0)
    }

    pub fn setWirelessIconDelay(&self, a0: &str) -> i32 {
        write_node(
            "/sys/class/power_supply/wireless/icon_delay",
            Some("/sys/class/oplus_chg/wireless/icon_delay"),
            a0,
        )
    }

    pub fn setWirelessIdtAdcTest(&self, a0: &str) -> i32 {
        write_node("/proc/wireless/idt_adc_test", None, a0)
    }

    pub fn setWirelessPenSoc(&self, a0: &str) -> i32 {
        write_node("/sys/class/oplus_wireless/pencil/rx_soc", None, a0)
    }

    pub fn setWirelessRXEnable(&self, a0: &str) -> i32 {
        write_node("/proc/wireless/enable_rx", None, a0)
    }

    pub fn setWirelessTXEnable(&self, a0: &str) -> i32 {
        write_node("/proc/wireless/enable_tx", None, a0)
    }

    pub fn setWirelessUserSleepMode(&self, a0: &str) -> i32 {
        write_node("/proc/wireless/user_sleep_mode", None, a0)
    }

    pub fn getChgOlcConfig(&self) -> String {
        read_node_str_single("/sys/class/oplus_chg/common/chg_olc_config")
    }

    pub fn setChgOlcConfig(&self, a0: &str) -> i32 {
        write_node_probed("/sys/class/oplus_chg/common/chg_olc_config", None, a0)
    }

    pub fn setSuperEnduranceStatus(&self, a0: &str) -> i32 {
        write_node_probed(
            "/sys/class/oplus_chg/common/super_endurance_mode_status",
            None,
            a0,
        )
    }

    pub fn setSuperEnduranceCount(&self, a0: &str) -> i32 {
        write_node_probed(
            "/sys/class/oplus_chg/common/super_endurance_mode_count",
            None,
            a0,
        )
    }

    pub fn setBobStatus(&self, a0: &str) -> i32 {
        write_node_probed("/sys/class/oplus_chg/common/bob_status", None, a0)
    }

    pub fn setPsySlowChgEn(&self, a0: &str) -> i32 {
        write_node_probed("/sys/class/oplus_chg/battery/slow_chg_en", None, a0)
    }

    pub fn getCpVbatDeviation(&self) -> i32 {
        clamp0(read_node_int_single("/proc/charger/cp_vbat_deviation"))
    }

    pub fn setBatteryLogPush(&self, a0: &str) -> i32 {
        write_node_probed("/sys/class/oplus_chg/common/battlog_push_config", None, a0)
    }

    pub fn getChargingModeInGsmCall(&self) -> i32 {
        self.lock_state().gsm_call_mode
    }

    pub fn setChargingModeInGsmCall(&self, a0: &str) -> i32 {
        let Some(mode) = parse_strict_i32(a0) else {
            return -1;
        };
        self.lock_state().gsm_call_mode = mode;
        0
    }

    pub fn getPsyBatterySN(&self) -> String {
        read_node_str(
            a52s::BATTERY_ID,
            Some("/sys/class/oplus_chg/battery/battery_sn"),
        )
    }

    pub fn getBattGaugeInfo(&self) -> String {
        let ic = read_node_str_single(a52s::BATTERY_CHARGER_IC_NAME);
        let ic_name = if ic.is_empty() { "SM5714" } else { ic.as_str() };
        let vbat_mv = clamp0(read_node_int_single(a52s::BATTERY_VOLTAGE_NOW)) / 1000;
        let ibat_ma = clamp0(read_node_int_single(a52s::BATTERY_CURRENT_NOW));
        let temp = clamp0(read_node_int_single(a52s::BATTERY_TEMP));
        let asoc = clamp0(read_node_int_single(a52s::BATTERY_FG_ASOC));
        let cycle = read_a52s_cycle_count();
        format!("ic={ic_name},vbat_mv={vbat_mv},ibat_ma={ibat_ma},temp={temp},asoc={asoc},cycle={cycle}")
    }
}
