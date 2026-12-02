// json_config.rs - ColorOS 16/17 `getChgConfig` batch JSON and flag handshake.

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
#[repr(transparent)]
pub struct ChgFuncFlag(pub i32);

impl ChgFuncFlag {
    pub const GET_UI_CHG_ICON_TYPE: Self = Self(0);
    pub const GET_UI_POWER_VALUE: Self = Self(1);
    pub const GET_DEVICE_POWER_VALUE: Self = Self(2);
    pub const GET_ADAPTER_POWER_VALUE: Self = Self(3);
    pub const GET_CPA_POWER_VALUE: Self = Self(4);
    pub const SET_CHG_UP_LIMIT_VALUE: Self = Self(5);
    pub const IS_SUPPORT_SINGLE_HYPER_SPEED: Self = Self(6);
    pub const GET_BATT_EXPANSION_STATE: Self = Self(7);
    pub const IS_SUPPORT_ECO_DESIGN: Self = Self(8);
    pub const SET_CHG_UP_LIMIT_STATE: Self = Self(14);
    pub const GET_BATT_UI_CYCLE_COUNT: Self = Self(20);
    pub const GET_BATTERY_TYPE: Self = Self(21);
    pub const BYPASS_STATUS: Self = Self(24);
    pub const BYPASS_SUPPORT: Self = Self(25);
    pub const GET_RX_DISABLE_STATUS: Self = Self(26);
    pub const GET_CHARGER_INFO: Self = Self(29);
    pub const GET_UPDATE: Self = Self(30);
    pub const GET_HANDSHAKE: Self = Self(31);
    pub const GET_POWERBANK_STATUS: Self = Self(44);
    pub const GET_WLS_POWERBANK_INFO: Self = Self(45);
    pub const GET_WLS_POWERBANK_STATUS: Self = Self(46);

    // Legacy aliases preserved for source compatibility.
    pub const LEGACY_TECHNOLOGY: Self = Self::GET_UI_CHG_ICON_TYPE;
    pub const LEGACY_WATTS: Self = Self::GET_UI_POWER_VALUE;
    pub const LEGACY_CPA_WATTS: Self = Self::GET_CPA_POWER_VALUE;
    pub const LEGACY_SUPER_SPEED: Self = Self::IS_SUPPORT_SINGLE_HYPER_SPEED;

    #[inline]
    pub const fn from_wire(value: i32) -> Self {
        Self(value)
    }

    #[inline]
    pub const fn to_wire(self) -> i32 {
        self.0
    }
}

#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct UpdateInputs {
    pub battery_rm: i32,
    pub otg_online: i32,
    pub usb_status: i32,
    pub pps_charging: i32,
    pub pps_charge_power: i32,
    pub fast_charge: i32,
    pub bms_status: i32,
    pub ui_icon_type: i32,
    pub ui_power: i32,
    pub cpa_power: i32,
    pub is_support_speed_charge: i32,
    pub bypass_chg_status: i32,
    pub charge_time_remaining: i32,
    pub battery_fcc: i32,
}

/// Build the 19-key `{"Update":{...}}` batch for `getChgConfig(29/30, ...)`.
pub fn build_update_json(v: &UpdateInputs) -> String {
    let pps_charging = if v.pps_charging > 0 || v.pps_charge_power > 0 { 1 } else { 0 };
    format!(
        concat!(
            "{{\"Update\":{{",
            "\"notifyCode\":0,",
            "\"batteryRm\":{},",
            "\"shortCHwStatus\":0,",
            "\"shortIcOtpStatus\":0,",
            "\"otgOnline\":{},",
            "\"usbStatus\":{},",
            "\"ppsCharging\":{},",
            "\"ppsChargePower\":{},",
            "\"fastCharge\":{},",
            "\"enableTx\":\"disable\",",
            "\"wlsAdapterPower\":0,",
            "\"bmsStatus\":{},",
            "\"uiIconType\":{},",
            "\"uiPower\":{},",
            "\"cpaPower\":{},",
            "\"isSupportSpeedCharge\":{},",
            "\"bypassChgStatus\":{},",
            "\"chargeTimeRemaining\":{},",
            "\"batteryFcc\":{}",
            "}}}}"
        ),
        v.battery_rm,
        v.otg_online,
        v.usb_status,
        pps_charging,
        v.pps_charge_power,
        v.fast_charge,
        v.bms_status,
        v.ui_icon_type,
        v.ui_power,
        v.cpa_power,
        v.is_support_speed_charge,
        v.bypass_chg_status,
        v.charge_time_remaining,
        v.battery_fcc,
    )
}

pub fn is_supported_flag(flag: i32) -> bool {
    matches!(
        flag,
        0 | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 14 | 20 | 21 | 24 | 25 | 26 | 29 | 30 | 31
    )
}

/// Reply to `getChgConfig(31, extra, callname)` matching ColorOS 17 `checkFlagSupport`.
pub fn handshake_response(extra: &str, _callname: i32, interface_version: i32) -> &'static str {
    if interface_version < 9 {
        return "-1";
    }
    match extra.trim().parse::<i32>() {
        Ok(flag) if is_supported_flag(flag) => "0",
        _ => "-1",
    }
}

pub fn manifest_interface_version() -> i32 {
    crate::m0::current_profile().version
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn chg_func_flag_is_the_wire_integer() {
        for raw in [0i32, 1, 2, 3, 4, 6, 20, 24, 25, 29, 30, 31, 44, -1, i32::MAX] {
            assert_eq!(ChgFuncFlag::from_wire(raw).to_wire(), raw);
        }
        assert_eq!(ChgFuncFlag::GET_UPDATE.to_wire(), 30);
        assert_eq!(ChgFuncFlag::GET_HANDSHAKE.to_wire(), 31);
    }

    fn sample() -> UpdateInputs {
        UpdateInputs {
            battery_rm: 4311,
            otg_online: 0,
            usb_status: 0,
            pps_charging: 0,
            pps_charge_power: 0,
            fast_charge: 1,
            bms_status: 0,
            ui_icon_type: 2,
            ui_power: 15,
            cpa_power: 15,
            is_support_speed_charge: 1,
            bypass_chg_status: 0,
            charge_time_remaining: 16,
            battery_fcc: 4500,
        }
    }

    #[test]
    fn update_json_has_all_nineteen_keys_in_order() {
        let s = build_update_json(&sample());
        let expected = concat!(
            "{\"Update\":{",
            "\"notifyCode\":0,",
            "\"batteryRm\":4311,",
            "\"shortCHwStatus\":0,",
            "\"shortIcOtpStatus\":0,",
            "\"otgOnline\":0,",
            "\"usbStatus\":0,",
            "\"ppsCharging\":0,",
            "\"ppsChargePower\":0,",
            "\"fastCharge\":1,",
            "\"enableTx\":\"disable\",",
            "\"wlsAdapterPower\":0,",
            "\"bmsStatus\":0,",
            "\"uiIconType\":2,",
            "\"uiPower\":15,",
            "\"cpaPower\":15,",
            "\"isSupportSpeedCharge\":1,",
            "\"bypassChgStatus\":0,",
            "\"chargeTimeRemaining\":16,",
            "\"batteryFcc\":4500",
            "}}"
        );
        assert_eq!(s, expected);
        assert_eq!(s.matches("\":").count() - 1, 19);
    }

    #[test]
    fn pps_charging_derived_from_power_or_flag() {
        let mut v = sample();
        v.pps_charging = 1;
        v.pps_charge_power = 25;
        let s = build_update_json(&v);
        assert!(s.contains("\"ppsCharging\":1,"));
        assert!(s.contains("\"ppsChargePower\":25,"));
    }

    #[test]
    fn handshake_supports_v12_and_rejects_invalid() {
        assert_eq!(handshake_response("30", 1, 12), "0");
        assert_eq!(handshake_response("24", 1, 12), "0");
        assert_eq!(handshake_response("30", 1, 11), "0");
        assert_eq!(handshake_response("30", 1, 9), "0");
        assert_eq!(handshake_response("30", 1, 6), "-1");
        assert_eq!(handshake_response("999", 1, 12), "-1");
        assert_eq!(handshake_response("30abc", 1, 12), "-1");
        assert_eq!(handshake_response("", 1, 12), "-1");
    }
}
