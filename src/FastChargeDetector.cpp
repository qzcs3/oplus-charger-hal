#include "charger/FastChargeDetector.h"

#include <fcntl.h>
#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "charger/ChargerConstants.h"

namespace vendor {
namespace oplus {
namespace hardware {
namespace charger {

namespace {

bool readIntNode(const char* path, int* out) {
    if (path == nullptr || path[0] == '\0') {
        return false;
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return false;
    }
    char buf[32] = {0};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) {
        return false;
    }
    buf[n] = '\0';
    char* end = nullptr;
    long v = std::strtol(buf, &end, 10);
    if (end == buf) {
        return false;
    }
    *out = static_cast<int>(v);
    return true;
}

bool readStringNode(const char* path, std::string* out) {
    if (path == nullptr || path[0] == '\0') {
        return false;
    }
    int fd = open(path, O_RDONLY);
    if (fd < 0) {
        return false;
    }
    char buf[64] = {0};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) {
        return false;
    }
    buf[n] = '\0';
    size_t len = std::strlen(buf);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r' || buf[len - 1] == ' ')) {
        buf[--len] = '\0';
    }
    out->assign(buf);
    return true;
}

const char* const kTechNames[] = {
    "UNKNOWN",  // 0
    "VOOC",     // 1
    "SVOOC",    // 2
    "PD",       // 3
    "QC",       // 4
    "PPS",      // 5
    "UFCS",     // 6
};

std::string envOrEmpty(const char* envName) {
    const char* value = std::getenv(envName);
    if (value != nullptr && value[0] != '\0') {
        return std::string(value);
    }
    return std::string();
}

std::string nodePathOrDefault(const char* explicitPath, const char* envName, const char* fallback) {
    if (explicitPath != nullptr && explicitPath[0] != '\0') {
        return std::string(explicitPath);
    }
    if (envName != nullptr) {
        const char* envVal = std::getenv(envName);
        if (envVal != nullptr && envVal[0] != '\0') {
            return std::string(envVal);
        }
    }
    return fallback ? std::string(fallback) : std::string();
}

int reportWatts(int watts) {
    if (watts <= 0 || watts == kReadError || watts == kIoError) {
        return 0;
    }
    return (watts < kMinReportWatts) ? 0 : watts;
}

bool isSamsungSuperFastType(const std::string& t) {
    return t.find("APDO") != std::string::npos ||
           t.find("PPS") != std::string::npos ||
           t.find("DC") != std::string::npos ||
           t.find("FPDO_DC") != std::string::npos;
}

bool isSamsungHvFastType(const std::string& t) {
    if (t == "HV_ERR") {
        return false;
    }
    return t == "AFC" ||
           t == "QC20" ||
           t == "QC30" ||
           t == "PD" ||
           t == "PDIC" ||
           t == "PD_HIGH" ||
           t == "HV_MAINS" ||
           t == "HV_PREPARE_MAINS" ||
           t.find("HV_") == 0;
}

}  // namespace

FastChargeDetector::FastChargeDetector() : FastChargeDetector(FastChargeNodes()) {}

FastChargeDetector::FastChargeDetector(const FastChargeNodes& nodes) {
    mOplusChargeTechnology = nodePathOrDefault(
            nodes.oplusChargeTechnology, "OPLUS_CHARGER_TECH_NODE",
            "/sys/class/oplus_chg/battery/charge_technology");
    mOplusFastCharge = nodePathOrDefault(
            nodes.oplusFastCharge, "OPLUS_CHARGER_FAST_NODE",
            "/sys/class/oplus_chg/battery/fast_charge");
    mOplusPpschgPower = nodePathOrDefault(
            nodes.oplusPpschgPower, nullptr,
            "/sys/class/oplus_chg/battery/ppschg_power");
    mPowerSupplyChargeTechnology = nodePathOrDefault(
            nodes.powerSupplyChargeTechnology, nullptr,
            "/sys/class/power_supply/battery/charge_technology");
    mPowerSupplyFastCharge = nodePathOrDefault(
            nodes.powerSupplyFastCharge, nullptr,
            "/sys/class/power_supply/battery/fast_charge");

    // Optional test fixture overrides (empty in normal A52s operation).
    mPumpExpress = nodes.pumpExpress ? std::string(nodes.pumpExpress)
                                     : envOrEmpty("OPLUS_CHARGER_PUMP_NODE");
    mAdapterCapacity = nodes.adapterCapacity ? std::string(nodes.adapterCapacity)
                                             : envOrEmpty("OPLUS_CHARGER_CAPACITY_NODE");

    // Verified Samsung A52s SM7325 sysfs nodes.
    mHvChargerStatus = nodePathOrDefault(
            nodes.hvChargerStatus, "OPLUS_CHARGER_HV_STATUS_NODE", a52s::kBatteryHvChargerStatus);
    mDirectChargingStatus = nodePathOrDefault(
            nodes.directChargingStatus, "OPLUS_CHARGER_DC_STATUS_NODE",
            a52s::kBatteryDirectChargingStatus);
    mChargingType = nodePathOrDefault(
            nodes.chargingType, "OPLUS_CHARGER_CHG_TYPE_NODE", a52s::kBatteryChargingType);
    mDcVbus = nodePathOrDefault(nodes.dcVbus, nullptr, a52s::kBatteryDcVbus);
    mDirectChargingIin = nodePathOrDefault(
            nodes.directChargingIin, nullptr, a52s::kBatteryDirectChargingIin);
    mAcOnline = nodePathOrDefault(nodes.acOnline, nullptr, a52s::kAcOnline);
    mUsbOnline = nodePathOrDefault(nodes.usbOnline, nullptr, a52s::kUsbOnline);
    mWirelessOnline = nodePathOrDefault(nodes.wirelessOnline, nullptr, a52s::kWirelessOnline);
    mBatteryStatus = nodePathOrDefault(nodes.batteryStatus, nullptr, a52s::kBatteryStatus);
    refresh();
}

int FastChargeDetector::classifyWatts(int watts) {
    if (watts >= kSuperVoocWatts) {
        return CHG_TECH_SVOOC;
    }
    if (watts >= kFastChargeWatts) {
        return CHG_TECH_VOOC;
    }
    return CHG_TECH_UNKNOWN;
}

const char* FastChargeDetector::technologyName(int id) {
    if (id < 0 || id >= static_cast<int>(sizeof(kTechNames) / sizeof(kTechNames[0]))) {
        return kTechNames[0];
    }
    return kTechNames[id];
}

int FastChargeDetector::technologyFromName(const std::string& name) {
    for (int i = 1; i < static_cast<int>(sizeof(kTechNames) / sizeof(kTechNames[0])); i++) {
        if (name == kTechNames[i]) {
            return i;
        }
    }
    return CHG_TECH_UNKNOWN;
}

bool FastChargeDetector::readOplusDriver(FastChargeState* state) const {
    std::string tech;
    bool haveTech = readStringNode(mOplusChargeTechnology.c_str(), &tech);
    if (!haveTech) {
        haveTech = readStringNode(mPowerSupplyChargeTechnology.c_str(), &tech);
    }
    if (!haveTech) {
        return false;
    }

    int fastCharge = 0;
    if (!readIntNode(mOplusFastCharge.c_str(), &fastCharge)) {
        if (!readIntNode(mPowerSupplyFastCharge.c_str(), &fastCharge)) {
            return false;
        }
    }

    int watts = 0;
    readIntNode(mOplusPpschgPower.c_str(), &watts);

    int type = technologyFromName(tech);
    if (type == CHG_TECH_UNKNOWN) {
        return false;
    }

    state->fastChgType = type;
    state->fastCharge = fastCharge;
    state->watts = reportWatts(watts);
    state->pumpEngaged = (fastCharge != 0);
    state->fromOplusDriver = true;
    state->valid = true;
    return true;
}

bool FastChargeDetector::readFixtureWatts(FastChargeState* state) const {
    if (mAdapterCapacity.empty()) {
        return false;
    }
    int watts = 0;
    if (!readIntNode(mAdapterCapacity.c_str(), &watts)) {
        return false;
    }
    int pump = 0;
    if (!mPumpExpress.empty()) {
        readIntNode(mPumpExpress.c_str(), &pump);
    }
    state->pumpEngaged = (pump != 0);
    state->watts = reportWatts(watts);
    state->fastChgType = classifyWatts(watts);
    state->fastCharge = (state->fastChgType == CHG_TECH_VOOC ||
                         state->fastChgType == CHG_TECH_SVOOC)
            ? 1
            : 0;
    state->fromOplusDriver = false;
    state->valid = true;
    return true;
}

bool FastChargeDetector::readSamsungCharger(FastChargeState* state) const {
    int acOnline = 0;
    int usbOnline = 0;
    int wlsOnline = 0;
    bool haveOnline = false;
    if (readIntNode(mAcOnline.c_str(), &acOnline)) haveOnline = true;
    if (readIntNode(mUsbOnline.c_str(), &usbOnline)) haveOnline = true;
    if (readIntNode(mWirelessOnline.c_str(), &wlsOnline)) haveOnline = true;

    std::string status;
    bool haveStatus = readStringNode(mBatteryStatus.c_str(), &status);
    bool isOffline = (haveOnline && acOnline == 0 && usbOnline == 0 && wlsOnline == 0) ||
                     (haveStatus && (status == "Discharging" || status == "Not charging"));
    if (isOffline) {
        state->pumpEngaged = false;
        state->watts = 0;
        state->fastChgType = CHG_TECH_UNKNOWN;
        state->fastCharge = 0;
        state->fromOplusDriver = false;
        state->valid = true;
        return true;
    }

    int dcStatus = 0;
    int hvStatus = 0;
    readIntNode(mDirectChargingStatus.c_str(), &dcStatus);
    readIntNode(mHvChargerStatus.c_str(), &hvStatus);

    std::string chgType;
    if (!readStringNode(mChargingType.c_str(), &chgType)) {
        readStringNode(a52s::kBatteryChgType, &chgType);
    }

    int watts = 0;
    bool pump = (dcStatus > 0);
    if (dcStatus > 0 || hvStatus >= 2 || isSamsungSuperFastType(chgType)) {
        // Samsung A52s 25W Super Fast Charging (PCA9468 PPS direct charger).
        int dcVbusMv = 0;
        int dcIinMa = 0;
        int measuredW = 0;
        if (readIntNode(mDcVbus.c_str(), &dcVbusMv) &&
            readIntNode(mDirectChargingIin.c_str(), &dcIinMa) &&
            dcVbusMv > 0 && dcIinMa > 0) {
            measuredW = static_cast<int>((static_cast<int64_t>(dcVbusMv) * dcIinMa) / 1000000LL);
        }
        watts = std::clamp(std::max(measuredW, kSuperVoocWatts), kSuperVoocWatts, kDeviceMaxWatts);
        pump = true;
    } else if (hvStatus == 1 || isSamsungHvFastType(chgType)) {
        // Samsung A52s 15W Adaptive Fast Charging (AFC / QC / 9V PD).
        watts = kFastChargeWatts;
    } else {
        // Standard 5V USB / 5V TA.
        watts = 0;
    }

    state->pumpEngaged = pump;
    state->watts = reportWatts(watts);
    state->fastChgType = classifyWatts(watts);
    state->fastCharge = (state->fastChgType == CHG_TECH_VOOC ||
                         state->fastChgType == CHG_TECH_SVOOC)
            ? 1
            : 0;
    state->fromOplusDriver = false;
    state->valid = true;
    return true;
}

void FastChargeDetector::refresh() {
    FastChargeState next;
    if (!readOplusDriver(&next)) {
        next = FastChargeState();
        if (!readFixtureWatts(&next)) {
            next = FastChargeState();
            readSamsungCharger(&next);
        }
    }
    std::lock_guard<std::mutex> guard(mLock);
    mState = next;
}

FastChargeState FastChargeDetector::state() const {
    std::lock_guard<std::mutex> guard(mLock);
    return mState;
}

int FastChargeDetector::getFastCharge() const {
    std::lock_guard<std::mutex> guard(mLock);
    return mState.fastCharge;
}

int FastChargeDetector::getFastChgType() const {
    std::lock_guard<std::mutex> guard(mLock);
    return mState.fastChgType;
}

int FastChargeDetector::getChargeTechnology() const {
    std::lock_guard<std::mutex> guard(mLock);
    return mState.fastChgType;
}

int FastChargeDetector::getPowerWatts() const {
    std::lock_guard<std::mutex> guard(mLock);
    return mState.watts;
}

bool FastChargeDetector::isPumpEngaged() const {
    std::lock_guard<std::mutex> guard(mLock);
    return mState.pumpEngaged;
}

}  // namespace charger
}  // namespace hardware
}  // namespace oplus
}  // namespace vendor
