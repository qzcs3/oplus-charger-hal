// FastChargeDetector.h - fast-charge / Super Fast Charging classification for
// Samsung Galaxy A52s 5G (SM7325: SM5714 main charger + PCA9468 25W PPS direct
// charger).
//
// Classification:
//   - If oplus_chg kernel driver is present (rare/test fixture), honor it.
//   - If an explicit wattage fixture node is supplied (OPLUS_CHARGER_CAPACITY_NODE
//     or nodes.adapterCapacity), classify watts using A52s thresholds:
//       >= 25 W -> SVOOC (id 2, Super Fast Charging)
//       >= 15 W -> VOOC  (id 1, Fast Charging)
//       <  15 W -> UNKNOWN (id 0, normal)
//   - Otherwise read live Samsung A52s power_supply nodes:
//       direct_charging_status == 1 || hv_charger_status >= 2 -> 25 W SVOOC
//       hv_charger_status == 1 || AFC/QC/PD charging_type     -> 15 W VOOC
//       otherwise (USB/TA/discharging)                        -> 0 W UNKNOWN
#pragma once

#include <chrono>
#include <mutex>
#include <string>

namespace vendor {
namespace oplus {
namespace hardware {
namespace charger {

struct FastChargeState {
    int fastChgType = 0;           // ChargeTechnology enum value
    int fastCharge = 0;            // 1 when fast charging (>= 15 W) is active
    int watts = 0;                 // reported charging power in watts (0, 15, 25+)
    bool pumpEngaged = false;      // true when PCA9468 direct-charge pump active
    bool valid = false;            // true after a completed refresh
    bool fromOplusDriver = false;  // true when oplus_chg driver answered
};

// The sysfs nodes the detector reads. Defaults are verified A52s SM7325 paths;
// fields may be overridden to point at fixture files during host/device tests.
struct FastChargeNodes {
    const char* oplusChargeTechnology = nullptr;
    const char* oplusFastCharge = nullptr;
    const char* oplusPpschgPower = nullptr;
    const char* powerSupplyChargeTechnology = nullptr;
    const char* powerSupplyFastCharge = nullptr;
    const char* pumpExpress = nullptr;
    const char* adapterCapacity = nullptr;
    const char* fastChgIndicator = nullptr;

    // Verified Samsung A52s SM7325 nodes:
    const char* hvChargerStatus = nullptr;
    const char* directChargingStatus = nullptr;
    const char* chargingType = nullptr;
    const char* dcVbus = nullptr;
    const char* directChargingIin = nullptr;
    const char* acOnline = nullptr;
    const char* usbOnline = nullptr;
    const char* wirelessOnline = nullptr;
    const char* batteryStatus = nullptr;
};

class FastChargeDetector {
public:
    FastChargeDetector();
    explicit FastChargeDetector(const FastChargeNodes& nodes);

    // Re-read every source and update the cached state unconditionally.
    void refresh();

    // Coalesced refresh for bursty Binder RPC callers: skips sysfs reads if a
    // valid sample was collected less than maxAgeMs ago (always refreshes when
    // fixture overrides are active).
    void refreshIfStale(int maxAgeMs = 250);

    // Cached accessors - these are what the AIDL getters return.
    int getFastCharge() const;
    int getFastChgType() const;
    int getChargeTechnology() const;
    int getPowerWatts() const;
    bool isPumpEngaged() const;

    FastChargeState state() const;

    // "VOOC" -> 1, "SVOOC" -> 2, "PD" -> 3, "QC" -> 4, "PPS" -> 5, "UFCS" -> 6.
    static int technologyFromName(const std::string& name);
    static const char* technologyName(int id);

    // Exposed for host and device unit tests.
    static int classifyWatts(int watts);

private:
    bool readOplusDriver(FastChargeState* state) const;
    bool readFixtureWatts(FastChargeState* state) const;
    bool readSamsungCharger(FastChargeState* state) const;

    std::string mOplusChargeTechnology;
    std::string mOplusFastCharge;
    std::string mOplusPpschgPower;
    std::string mPowerSupplyChargeTechnology;
    std::string mPowerSupplyFastCharge;
    std::string mPumpExpress;
    std::string mAdapterCapacity;
    std::string mHvChargerStatus;
    std::string mDirectChargingStatus;
    std::string mChargingType;
    std::string mAcOnline;
    std::string mUsbOnline;
    std::string mWirelessOnline;
    std::string mBatteryStatus;
    bool mCheckOplusDriver = false;
    bool mHasFixtureOverride = false;

    mutable std::mutex mLock;
    FastChargeState mState;
    std::chrono::steady_clock::time_point mLastRefresh{};
};

}  // namespace charger
}  // namespace hardware
}  // namespace oplus
}  // namespace vendor
