// ChargerConstants.h - sysfs paths, charge-technology ids and the fast-charge
// thresholds used by the OplusCharger HAL on Samsung Galaxy A52s 5G (SM7325).
#pragma once

#include <string>
#if defined(__ANDROID__)
#include <sys/system_properties.h>
#endif

namespace vendor {
namespace oplus {
namespace hardware {
namespace charger {

// ---------------------------------------------------------------------------
// Charge technology ids
//
// The charge technologies reported by the vendor charger driver:
//   VOOC = 1, SVOOC = 2, PD = 3, QC = 4, PPS = 5, UFCS = 6,
// with UNKNOWN = 0.
// ---------------------------------------------------------------------------
enum ChargeTechnology {
    CHG_TECH_UNKNOWN = 0,
    CHG_TECH_VOOC = 1,
    CHG_TECH_SVOOC = 2,
    CHG_TECH_PD = 3,
    CHG_TECH_QC = 4,
    CHG_TECH_PPS = 5,
    CHG_TECH_UFCS = 6,
};

// Name -> id, as spelled by the vendor charger driver.
const char* chargeTechnologyName(int id);

// ---------------------------------------------------------------------------
// Fast-charge thresholds (watts) for Samsung Galaxy A52s 5G (SM7325).
//
// Hardware capabilities verified on A52s (SM5714 + PCA9468 direct charger):
//   < 15 W  -> standard USB/TA (normal, report 0 W badge)
//   15..24W -> 15 W AFC / QC / 9V PD Fast Charging (VOOC / uiIconType 2)
//   >= 25 W -> 25 W PPS Direct Charging Super Fast Charging (SVOOC / uiIconType 3)
// ---------------------------------------------------------------------------
const int kFastChargeWatts = 15;
const int kSuperVoocWatts = 25;
const int kMinReportWatts = 15;
const int kDeviceMaxWatts = 25;

// ---------------------------------------------------------------------------
// Verified A52s 5G (SM7325, 5.4.302-NovaKernel) Samsung power_supply / CCIC
// sysfs paths. Zero MediaTek / Transsion / Snapdragon 8 Elite paths.
// ---------------------------------------------------------------------------
namespace a52s {
const char kBatteryCapacity[] = "/sys/class/power_supply/battery/capacity";
const char kBatteryRawSoc[] = "/sys/class/power_supply/battery/batt_read_raw_soc";
const char kBatteryStatus[] = "/sys/class/power_supply/battery/status";
const char kBatteryHealth[] = "/sys/class/power_supply/battery/health";
const char kBatteryVoltageNow[] = "/sys/class/power_supply/battery/voltage_now";
const char kBatteryInbatVoltage[] = "/sys/class/power_supply/battery/batt_inbat_voltage";
const char kBatteryCurrentNow[] = "/sys/class/power_supply/battery/current_now";
const char kBatteryCurrentAvg[] = "/sys/class/power_supply/battery/current_avg";
const char kBatteryTemp[] = "/sys/class/power_supply/battery/temp";
const char kBatteryChgTemp[] = "/sys/class/power_supply/battery/chg_temp";
const char kBatteryChargeFull[] = "/sys/class/power_supply/battery/charge_full";
const char kBatteryChargeCounter[] = "/sys/class/power_supply/battery/charge_counter";
const char kBatteryChargeNow[] = "/sys/class/power_supply/battery/charge_now";
const char kBatteryCycle[] = "/sys/class/power_supply/battery/battery_cycle";
const char kBatteryFgCycle[] = "/sys/class/power_supply/battery/fg_cycle";
const char kBatteryFgAsoc[] = "/sys/class/power_supply/battery/fg_asoc";
const char kBatteryTechnology[] = "/sys/class/power_supply/battery/technology";
const char kBatteryId[] = "/sys/class/power_supply/battery/batt_battery_id";
const char kBatteryChargerIcName[] = "/sys/class/power_supply/battery/charger_ic_name";
const char kBatteryTimeToFullNow[] = "/sys/class/power_supply/battery/time_to_full_now";
const char kBatteryChargingType[] = "/sys/class/power_supply/battery/charging_type";
const char kBatteryChgType[] = "/sys/class/power_supply/battery/chg_type";
const char kBatteryHvChargerStatus[] = "/sys/class/power_supply/battery/hv_charger_status";
const char kBatteryDirectChargingStatus[] = "/sys/class/power_supply/battery/direct_charging_status";
const char kBatteryDirectChargingIin[] = "/sys/class/power_supply/battery/direct_charging_iin";
const char kBatteryDcVbus[] = "/sys/class/power_supply/battery/dc_vbus";
const char kBatteryVoterStatus[] = "/sys/class/power_supply/battery/voter_status";
const char kBatterySlateMode[] = "/sys/class/power_supply/battery/batt_slate_mode";
const char kBatteryPassThrough[] = "/sys/class/power_supply/battery/pass_through";
const char kBatterySiopLevel[] = "/sys/class/power_supply/battery/siop_level";
const char kBatteryOtgControl[] = "/sys/class/power_supply/battery/charge_otg_control";
const char kBatteryShipMode[] = "/sys/class/power_supply/battery/batt_shipmode_test";

const char kAcOnline[] = "/sys/class/power_supply/ac/online";
const char kUsbOnline[] = "/sys/class/power_supply/usb/online";
const char kOtgOnline[] = "/sys/class/power_supply/otg/online";
const char kSm5714OtgOnline[] = "/sys/class/power_supply/sm5714-otg/online";
const char kWirelessOnline[] = "/sys/class/power_supply/wireless/online";

const char kCcicWater[] = "/sys/class/sec/ccic/water";
const char kCcicState[] = "/sys/class/sec/ccic/state";

// Vendor-scoped property only (never persist.sys.* under Treble Enforcing).
const char kBypassProp[] = "persist.vendor.oplus.charger.bypass_state";
}  // namespace a52s

#if defined(__ANDROID__)
inline bool isBypassPropEnabled() {
    char val[PROP_VALUE_MAX] = {0};
    __system_property_get(a52s::kBypassProp, val);
    return (val[0] == '1');
}
#else
inline bool isBypassPropEnabled() {
    return false;
}
#endif

// ---------------------------------------------------------------------------
// Error sentinels - verified from donor ColorOS 17 V12 binary
// (vendor.oplus.hardware.charger.ChargerErrorCode):
//   ERR_FILE_FAILURE_ACCESS = INT32_MIN       (0x80000000)
//   ERR_FILE_FAILURE_OPEN   = INT32_MIN + 1   (0x80000001)
//   ERR_FILE_FAILURE_READ   = INT32_MIN + 2   (0x80000002)
//   ERR_FILE_FAILURE_WRITE  = INT32_MIN + 3   (0x80000003)
//   ERR_FILE_NOT_EXIST      = INT32_MIN + 4   (0x80000004)
// ---------------------------------------------------------------------------
const int kReadError = (int)0x80000000;      // -2147483648
const int kOpenError = (int)0x80000001;      // -2147483647
const int kIoError = (int)0x80000002;        // -2147483646
const int kWriteError = (int)0x80000003;     // -2147483645
const int kParseError = (int)0x80000000;

}  // namespace charger
}  // namespace hardware
}  // namespace oplus
}  // namespace vendor
