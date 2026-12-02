// Charger.cpp - node-backed ICharger accessors adapted for Samsung Galaxy A52s 5G
// (SM7325 / SM5714 + PCA9468 / 5.4.302-NovaKernel) and ColorOS 17 AIDL V12.
#include "charger/Charger.h"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

#include "charger/ChargerConstants.h"

namespace vendor {
namespace oplus {
namespace hardware {
namespace charger {

namespace {

static std::atomic<int> sOtgSwitchState{0};

bool parseStrictInt(const std::string& raw, int* out) {
    if (raw.empty()) {
        return false;
    }
    size_t start = 0;
    while (start < raw.size() && std::isspace(static_cast<unsigned char>(raw[start]))) {
        ++start;
    }
    size_t endPos = raw.size();
    while (endPos > start && std::isspace(static_cast<unsigned char>(raw[endPos - 1]))) {
        --endPos;
    }
    if (start >= endPos) {
        return false;
    }
    std::string trimmed = raw.substr(start, endPos - start);
    char* end = nullptr;
    errno = 0;
    long v = std::strtol(trimmed.c_str(), &end, 10);
    if (errno != 0 || end == trimmed.c_str() || *end != '\0') {
        return false;
    }
    if (v < INT_MIN || v > INT_MAX) {
        return false;
    }
    *out = static_cast<int>(v);
    return true;
}

int readNodeIntSingle(const char* path) {
    if (path == nullptr || path[0] == '\0') {
        return kReadError;
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return kReadError;
    }
    char buf[32] = {0};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n < 0) {
        return kIoError;
    }
    buf[n] = '\0';
    int value = 0;
    if (!parseStrictInt(std::string(buf), &value)) {
        return kReadError;
    }
    return (value == kParseError) ? kReadError : value;
}

int readNodeInt(const char* primary, const char* secondary) {
    int v = readNodeIntSingle(primary);
    if (v != kReadError && v != kIoError) {
        return v;
    }
    if (secondary != nullptr) {
        return readNodeIntSingle(secondary);
    }
    return v;
}

std::string readNodeStrSingle(const char* path) {
    if (path == nullptr || path[0] == '\0') {
        return std::string();
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return std::string();
    }
    char buf[512] = {0};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) {
        return std::string();
    }
    buf[n] = '\0';
    size_t len = static_cast<size_t>(n);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) {
        buf[--len] = '\0';
    }
    return std::string(buf, len);
}

std::string readNodeStr(const char* primary, const char* secondary) {
    std::string s = readNodeStrSingle(primary);
    if (!s.empty()) {
        return s;
    }
    if (secondary != nullptr) {
        return readNodeStrSingle(secondary);
    }
    return std::string();
}

int writeNode(const char* primary, const char* secondary, const std::string& value) {
    size_t len = value.size();
    if (len == 0 || len > 16) {
        return -1;
    }
    int fd = (primary != nullptr) ? open(primary, O_WRONLY) : -1;
    if (fd < 0 && secondary != nullptr) {
        fd = open(secondary, O_WRONLY);
    }
    if (fd < 0) {
        return kReadError;
    }
    ssize_t written = write(fd, value.c_str(), len);
    close(fd);
    if (written < 0) {
        return kWriteError;
    }
    return static_cast<int>(written);
}

// Parse Samsung sec_battery /sys/class/power_supply/battery/voter_status lines:
//   "IV: voter=VOTER_CABLE type=Min v=5000"
//   "ICL: voter=VOTER_AICL type=Min v=1100"
bool readVoterValue(const char* prefix, int* outVal) {
    int fd = open(a52s::kBatteryVoterStatus, O_RDONLY);
    if (fd < 0) {
        return false;
    }
    char buf[2048] = {0};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) {
        return false;
    }
    buf[n] = '\0';
    std::string text(buf, static_cast<size_t>(n));
    std::string needle = std::string(prefix) + ": voter=";
    size_t pos = text.find(needle);
    if (pos == std::string::npos) {
        return false;
    }
    size_t lineEnd = text.find('\n', pos);
    std::string line = (lineEnd == std::string::npos)
            ? text.substr(pos)
            : text.substr(pos, lineEnd - pos);
    size_t vPos = line.find(" v=");
    if (vPos == std::string::npos) {
        return false;
    }
    return parseStrictInt(line.substr(vPos + 3), outVal);
}

int clamp0(int val) {
    return (val == kReadError || val == kIoError || val == kParseError) ? 0 : val;
}

int readA52sCycleCount() {
    int cc = readNodeIntSingle(a52s::kBatteryCycle);
    if (cc != kReadError && cc != kIoError && cc >= 0) {
        return cc;
    }
    int fg = readNodeIntSingle(a52s::kBatteryFgCycle);
    if (fg != kReadError && fg != kIoError && fg >= 0) {
        return fg;
    }
    return 0;
}

}  // namespace

::ndk::ScopedAStatus Charger::VolDividerIcWorkModeSet(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/da9313/work_mode", "/proc/oplus_charge_pump/work_mode", value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getAcType(int* _out) {
    std::string t = readNodeStr(a52s::kBatteryChargingType, a52s::kBatteryChgType);
    if (t == "HV_ERR") {
        *_out = 0;
    } else if (t == "USB" || t == "USB_CDP") {
        *_out = 1;
    } else if (t == "TA" || t == "AFC" || t == "QC20" || t == "QC30" ||
               t.find("PD") == 0 || t.find("HV_") == 0) {
        *_out = 2;
    } else {
        *_out = 0;
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getBattAuthenticate(int* _out) {
    int val = readNodeInt("/sys/class/power_supply/battery/authenticate",
                          "/sys/class/oplus_chg/battery/authenticate");
    // Samsung A52s stock battery does not expose OPlus authenticate; default 1 (genuine).
    *_out = (val == kReadError || val == kIoError) ? 1 : val;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getBattPPSChgIng(int* _out) {
    int val = readNodeInt("/sys/class/oplus_chg/battery/ppschg_ing",
                          a52s::kBatteryDirectChargingStatus);
    *_out = (clamp0(val) > 0) ? 1 : 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getBattPPSChgPower(int* _out) {
    if (mFastCharge) {
        mFastCharge->refreshIfStale();
        *_out = mFastCharge->getPowerWatts();
    } else {
        *_out = 0;
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getBattParamNoplug(std::string* _out) {
    *_out = readNodeStrSingle("/proc/batt_param_noplug");
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getBattShortIcOtpStatus(int* _out) {
    *_out = clamp0(readNodeInt("/sys/class/power_supply/battery/short_ic_otp_status",
                               "/sys/class/oplus_chg/battery/short_ic_otp_status"));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getBattSubCurrent(int* _out) {
    // A52s is single-cell; report smoothed current_avg (mA).
    *_out = clamp0(readNodeIntSingle(a52s::kBatteryCurrentAvg));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getBatteryVoltageNow(int* _out) {
    // Verified ColorOS 17 QTI donor contract: /sys/class/power_supply/battery/voltage_now (uV).
    *_out = readNodeIntSingle(a52s::kBatteryVoltageNow);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getChargerCoolDown(int* _out) {
    // Translate Samsung siop_level (100 = unthrottled, 0 = stopped) into OPlus
    // cool_down level (0 = unthrottled, 1..10 = progressively throttled).
    int siop = readNodeIntSingle(a52s::kBatterySiopLevel);
    if (siop == kReadError || siop == kIoError) {
        *_out = 0;
    } else {
        int clamped = std::clamp(siop, 0, 100);
        *_out = (100 - clamped) / 10;
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getChargerCriticalLog(int* _out) {
    *_out = clamp0(readNodeIntSingle("/proc/charger_critical_log"));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getChargerIdVolt(int* _out) {
    // Report negotiated input bus voltage in uV from PCA9468 direct charger or SM5714 IV voter.
    int dcStatus = clamp0(readNodeIntSingle(a52s::kBatteryDirectChargingStatus));
    if (dcStatus > 0) {
        int dcVbusMv = readNodeIntSingle(a52s::kBatteryDcVbus);
        if (dcVbusMv > 0 && dcVbusMv != kReadError && dcVbusMv != kIoError) {
            *_out = dcVbusMv * 1000;
            return ::ndk::ScopedAStatus::ok();
        }
    }
    int ivMv = 0;
    if (readVoterValue("IV", &ivMv) && ivMv > 0) {
        *_out = ivMv * 1000;
        return ::ndk::ScopedAStatus::ok();
    }
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getChargerLog(int* _out) {
    *_out = clamp0(readNodeIntSingle("/proc/charger_log"));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getDevinfoFastchg(std::string* _out) {
    std::string s = readNodeStrSingle("/proc/devinfo/fastchg");
    if (s.empty()) {
        s = readNodeStrSingle(a52s::kBatteryChargerIcName);
    }
    *_out = s;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getParallelChgMosTestResult(int* _out) {
    *_out = clamp0(readNodeIntSingle("/sys/class/oplus_chg/battery/parallel_chg_mos_test"));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyAcOnline(int* _out) {
    *_out = clamp0(readNodeIntSingle(a52s::kAcOnline));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatteryCC(int* _out) {
    *_out = readA52sCycleCount();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatteryCurrentNow(int* _out) {
    *_out = readNodeIntSingle(a52s::kBatteryCurrentNow);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatteryFcc(int* _out) {
    int raw = readNodeIntSingle(a52s::kBatteryChargeFull);
    if (raw != kReadError && raw != kIoError) {
        raw /= 1000;  // uAh -> mAh (4500000 -> 4500)
    }
    *_out = raw;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatteryHmac(int* _out) {
    *_out = readNodeIntSingle("/proc/charger/hmac");
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatteryLevel(int* _out) {
    *_out = readNodeIntSingle(a52s::kBatteryCapacity);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatteryNotify(int* _out) {
    // Return 0 (no abnormal battery warning flags) on A52s.
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatteryPchg(int* _out) {
    *_out = readA52sCycleCount();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatteryPchgResetCount(int* _out) {
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatteryRm(int* _out) {
    int raw = readNodeIntSingle(a52s::kBatteryChargeCounter);
    if (raw != kReadError && raw != kIoError) {
        raw /= 1000;  // uAh -> mAh
    }
    *_out = raw;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatteryShortFeature(int* _out) {
    *_out = readNodeInt("/sys/class/power_supply/battery/short_c_hw_feature",
                        "/sys/class/oplus_chg/battery/short_c_hw_feature");
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatteryShortStatus(int* _out) {
    *_out = clamp0(readNodeInt("/sys/class/power_supply/battery/short_c_hw_status",
                               "/sys/class/oplus_chg/battery/short_c_hw_status"));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatteryStatus(std::string* _out) {
    *_out = readNodeStrSingle(a52s::kBatteryStatus);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatteryTemp(int* _out) {
    *_out = readNodeIntSingle(a52s::kBatteryTemp);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyInputCurrent(int* _out) {
    int dcStatus = clamp0(readNodeIntSingle(a52s::kBatteryDirectChargingStatus));
    if (dcStatus > 0) {
        int iin = readNodeIntSingle(a52s::kBatteryDirectChargingIin);
        if (iin >= 0 && iin != kReadError && iin != kIoError) {
            *_out = iin;
            return ::ndk::ScopedAStatus::ok();
        }
    }
    int iclMa = 0;
    if (readVoterValue("ICL", &iclMa) && iclMa >= 0) {
        *_out = iclMa;
        return ::ndk::ScopedAStatus::ok();
    }
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyOtgOnline(int* _out) {
    int val = readNodeInt(a52s::kOtgOnline, a52s::kSm5714OtgOnline);
    *_out = (clamp0(val) > 0) ? 1 : 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyOtgSwitch(int* _out) {
    int online = clamp0(readNodeInt(a52s::kOtgOnline, a52s::kSm5714OtgOnline));
    *_out = (online > 0) ? 1 : sOtgSwitchState.load();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyPcPortOnline(int* _out) {
    *_out = clamp0(readNodeIntSingle("/sys/class/power_supply/pc_port/online"));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyQGVbatDeviation(int* _out) {
    *_out = clamp0(readNodeIntSingle("/proc/charger/qg_vbat_deviation"));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyTypeOrientation(int* _out) {
    // Only read genuine Type-C CC orientation node; do not cross-wire to
    // /sys/class/sec/ccic/state (which reports attach state, not CC1/CC2).
    int val = readNodeInt("/sys/class/power_supply/usb/typec_cc_orientation",
                          "/sys/class/oplus_chg/usb/typec_cc_orientation");
    *_out = clamp0(val);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyUsbOnline(int* _out) {
    *_out = clamp0(readNodeIntSingle(a52s::kUsbOnline));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyUsbStatus(int* _out) {
    // usb_status bitmask: bit 0 = liquid/moisture detected in USB-C port.
    // On Samsung A52s, /sys/class/sec/ccic/water reports 1 when moisture is
    // present and 0 when dry. Never return charger/online here.
    int water = readNodeIntSingle(a52s::kCcicWater);
    *_out = (water != kReadError && water != kIoError && water > 0) ? 1 : 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyWirelessRX(std::string* _out) {
    *_out = std::string();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyWirelessRxVersion(std::string* _out) {
    *_out = std::string();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyWirelessTX(std::string* _out) {
    *_out = std::string();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyWirelessTxVersion(std::string* _out) {
    *_out = std::string();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getQgVbatDeviation(int* _out) {
    *_out = clamp0(readNodeIntSingle("/proc/charger/qg_vbat_deviation"));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getQuickModeGain(std::string* _out) {
    *_out = std::string();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getReserveSocDebug(std::string* _out) {
    *_out = readNodeStrSingle("/proc/charger/reserve_soc_debug");
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getUsbInputCurrentNow(int* _out) {
    return getPsyInputCurrent(_out);
}

::ndk::ScopedAStatus Charger::getUsbPrimalType(int* _out) {
    std::string t = readNodeStr(a52s::kBatteryChargingType, a52s::kBatteryChgType);
    if (t == "HV_ERR") {
        *_out = 0;
    } else if (t == "USB") {
        *_out = 1;
    } else if (t == "USB_CDP") {
        *_out = 2;
    } else if (t == "TA") {
        *_out = 3;
    } else if (t == "AFC" || t == "QC20" || t == "QC30" || t.find("HV_") == 0) {
        *_out = 4;
    } else if (t.find("PD") == 0 || t.find("APDO") != std::string::npos) {
        *_out = 5;
    } else {
        *_out = 0;
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getWiredOtgOnline(int* _out) {
    return getPsyOtgOnline(_out);
}

::ndk::ScopedAStatus Charger::getWirelessAdapterPower(int* _out) {
    *_out = 0;  // A52s has no wireless charging coil
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getWirelessCapacity(int* _out) {
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getWirelessChargePumpEn(int* _out) {
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getWirelessCurrentNow(int* _out) {
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getWirelessDeviated(std::string* _out) {
    *_out = std::string();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getWirelessOnline(int* _out) {
    *_out = clamp0(readNodeIntSingle(a52s::kWirelessOnline));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getWirelessPenPresent(int* _out) {
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getWirelessPtmcId(int* _out) {
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getWirelessRXEnable(int* _out) {
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getWirelessRealType(int* _out) {
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getWirelessTXEnable(std::string* _out) {
    *_out = "disable";
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getWirelessUserSleepMode(int* _out) {
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getWirelessVoltageNow(int* _out) {
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setChargeEMMode(const std::string& value0, int* _out) {
    *_out = writeNode("/sys/class/power_supply/battery/em_mode", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setChargerCoolDown(const std::string& value0, int* _out) {
    // Strictly validate numeric OPlus cool_down level (0..100, where 0 = max
    // speed and higher = stronger throttling) and translate monotonically to
    // Samsung siop_level (100 = max speed, 10 = max throttle; never write 0,
    // which halts charging on Samsung sec_battery).
    int level = 0;
    if (!parseStrictInt(value0, &level) || level < 0 || level > 100) {
        *_out = -1;
        return ::ndk::ScopedAStatus::ok();
    }
    int siop = std::clamp(100 - level * 10, 10, 100);
    std::string siopStr = std::to_string(siop);
    const char* envSiop = std::getenv("OPLUS_CHARGER_SIOP_NODE");
    const char* siopPath = (envSiop != nullptr && envSiop[0] != '\0')
            ? envSiop
            : a52s::kBatterySiopLevel;
    *_out = writeNode(siopPath, nullptr, siopStr);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setChargerCriticalLog(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/charger_critical_log", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setChargerCycle(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/charger_cycle", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setChargerFactoryModeTest(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/charger/charger_factorymode_test", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setChargerLog(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/charger_log", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setFastchgFwUpdate(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/fastchg_fw_update", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setPsyOtgSwitch(const std::string& value0, int* _out) {
    int parsed = -1;
    if (value0 == "1" || value0 == "true") {
        parsed = 1;
    } else if (value0 == "0" || value0 == "false") {
        parsed = 0;
    } else {
        int num = 0;
        if (parseStrictInt(value0, &num) && (num == 0 || num == 1)) {
            parsed = num;
        }
    }
    if (parsed < 0) {
        *_out = -1;
        return ::ndk::ScopedAStatus::ok();
    }
    std::string valStr = (parsed == 1) ? "1" : "0";
    const char* envOtg = std::getenv("OPLUS_CHARGER_OTG_NODE");
    const char* otgPath = (envOtg != nullptr && envOtg[0] != '\0')
            ? envOtg
            : a52s::kBatteryOtgControl;
    int rc = writeNode(otgPath, nullptr, valStr);
    if (rc >= 0) {
        sOtgSwitchState.store(parsed);
    }
    *_out = rc;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setReserveSocDebug(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/charger/reserve_soc_debug", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setShipMode(const std::string& value0, int* _out) {
    int parsed = -1;
    if (!parseStrictInt(value0, &parsed) || (parsed != 0 && parsed != 1)) {
        *_out = -1;
        return ::ndk::ScopedAStatus::ok();
    }
    const char* envShip = std::getenv("OPLUS_CHARGER_SHIP_NODE");
    const char* shipPath = (envShip != nullptr && envShip[0] != '\0')
            ? envShip
            : a52s::kBatteryShipMode;
    *_out = writeNode(shipPath, nullptr, std::to_string(parsed));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setSmartCoolDown(int /*arg0*/, int /*arg1*/,
                                               const std::string& value2, int* _out) {
    return setChargerCoolDown(value2, _out);
}

::ndk::ScopedAStatus Charger::setTbattPwrOff(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/tbatt_pwroff", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setUsbPrimalType(const std::string& value0, int* _out) {
    *_out = writeNode("/sys/class/power_supply/usb/primal_type",
                      "/sys/class/oplus_chg/usb/primal_type", value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setWirelessChargePumpEn(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/wireless/charge_pump_en", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setWirelessFtmMode(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/wireless/ftm_mode", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setWirelessIconDelay(const std::string& value0, int* _out) {
    *_out = writeNode("/sys/class/power_supply/wireless/icon_delay",
                      "/sys/class/oplus_chg/wireless/icon_delay", value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setWirelessIdtAdcTest(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/wireless/idt_adc_test", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setWirelessPenSoc(const std::string& value0, int* _out) {
    *_out = writeNode("/sys/class/oplus_wireless/pencil/rx_soc", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setWirelessRXEnable(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/wireless/enable_rx", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setWirelessTXEnable(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/wireless/enable_tx", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setWirelessUserSleepMode(const std::string& value0, int* _out) {
    *_out = writeNode("/proc/wireless/user_sleep_mode", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getChgOlcConfig(std::string* _out) {
    *_out = readNodeStrSingle("/sys/class/oplus_chg/common/chg_olc_config");
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setChgOlcConfig(const std::string& value0, int* _out) {
    *_out = writeNode("/sys/class/oplus_chg/common/chg_olc_config", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setSuperEnduranceStatus(const std::string& value0, int* _out) {
    *_out = writeNode("/sys/class/oplus_chg/common/super_endurance_mode_status", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setSuperEnduranceCount(const std::string& value0, int* _out) {
    *_out = writeNode("/sys/class/oplus_chg/common/super_endurance_mode_count", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setBobStatus(const std::string& value0, int* _out) {
    *_out = writeNode("/sys/class/oplus_chg/common/bob_status", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setPsySlowChgEn(const std::string& value0, int* _out) {
    *_out = writeNode("/sys/class/oplus_chg/battery/slow_chg_en", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getCpVbatDeviation(int* _out) {
    *_out = clamp0(readNodeIntSingle("/proc/charger/cp_vbat_deviation"));
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setBatteryLogPush(const std::string& value0, int* _out) {
    *_out = writeNode("/sys/class/oplus_chg/common/battlog_push_config", nullptr, value0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyBatterySN(std::string* _out) {
    // A52s does not expose an ASCII battery serial number node (batt_battery_id
    // is an integer ADC type id "0", not a serial number). Return "" cleanly.
    *_out = readNodeStrSingle("/sys/class/oplus_chg/battery/battery_sn");
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getBattGaugeInfo(std::string* _out) {
    std::string ic = readNodeStrSingle(a52s::kBatteryChargerIcName);
    int vbatUv = clamp0(readNodeIntSingle(a52s::kBatteryVoltageNow));
    int ibatMa = clamp0(readNodeIntSingle(a52s::kBatteryCurrentNow));
    int temp = clamp0(readNodeIntSingle(a52s::kBatteryTemp));
    int asoc = clamp0(readNodeIntSingle(a52s::kBatteryFgAsoc));
    int cycle = readA52sCycleCount();
    char buf[256];
    std::snprintf(buf, sizeof(buf),
                  "ic=%s,vbat_mv=%d,ibat_ma=%d,temp=%d,asoc=%d,cycle=%d",
                  ic.empty() ? "SM5714" : ic.c_str(),
                  vbatUv / 1000, ibatMa, temp, asoc, cycle);
    *_out = buf;
    return ::ndk::ScopedAStatus::ok();
}

}  // namespace charger
}  // namespace hardware
}  // namespace oplus
}  // namespace vendor
