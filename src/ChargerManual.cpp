// ChargerManual.cpp - hand-written ICharger V12 methods adapted for ColorOS 17
// on Samsung Galaxy A52s 5G (SM7325 / SM5714 + PCA9468).
#include "charger/Charger.h"

#include <android/log.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <poll.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <string>
#include <vector>

#include "charger/BypassPolicy.h"
#include "charger/ChargerConstants.h"
#include "debug_log.h"

namespace vendor {
namespace oplus {
namespace hardware {
namespace charger {

namespace {

const char kLogTag[] = "vendor.oplus.hardware.charger-V12-service";

// ---------------------------------------------------------------------------
// TestKit::KernelTest - /dev/chg_test_kit ioctl bridge (OPlus-only device;
// cleanly returns -ENODEV / empty when absent on A52s).
// ---------------------------------------------------------------------------
const char kTestKitDevice[] = "/dev/chg_test_kit";
const unsigned int kIoctlGetName = 0x4004f601;
const unsigned int kIoctlGetFeatureList = 0x9000f604;
const unsigned int kIoctlGetFeatureNum = 0x8004f605;
const unsigned int kIoctlRunTest = 0x9000f606;

class KernelTest {
public:
    ~KernelTest() { close(); }

    int open() {
        if (mFd >= 0) {
            return 0;
        }
        mFd = ::open(kTestKitDevice, O_RDWR);
        return (mFd < 0) ? -ENODEV : 0;
    }
    void close() {
        if (mFd >= 0) {
            ::close(mFd);
            mFd = -1;
        }
    }
    int getFeatureNum(unsigned int* num) {
        if (mFd < 0) return -ENODEV;
        return (ioctl(mFd, kIoctlGetFeatureNum, num) < 0) ? errno : 0;
    }
    int getFeatureList(std::string* out) {
        if (mFd < 0) return -ENODEV;
        char buf[512] = {0};
        if (ioctl(mFd, kIoctlGetFeatureList, buf) < 0) return errno;
        buf[sizeof(buf) - 1] = '\0';
        out->assign(buf);
        return 0;
    }
    int getName(unsigned int index, std::string* out) {
        if (mFd < 0) return -ENODEV;
        unsigned int idx = index;
        if (ioctl(mFd, kIoctlGetName, &idx) < 0) return errno;
        *out = std::to_string(idx);
        return 0;
    }
    int runTest(unsigned int index, std::string* out) {
        if (mFd < 0) return -ENODEV;
        struct {
            unsigned int index;
            char text[504];
        } payload;
        std::memset(&payload, 0, sizeof(payload));
        payload.index = index;
        if (ioctl(mFd, kIoctlRunTest, &payload) < 0) return errno;
        out->assign(payload.text);
        return 0;
    }

private:
    int mFd = -1;
};

struct ChargerState {
    std::mutex mu;
    int customSelectChgMode = 0;
    int smartChgMode = 0;
    int gsmCallMode = 0;
    int bccExpStatus = 0;
    int bmsHeatingStatus = 0;
    int bmsHeatingRunningStatus = 0;
    int chgExchangeMesgInit = 0;
    int chgExchangeSohMesgInit = 0;
    int uiSohValue = 100;
    int screenStatus = 0;
    int batteryLogPush = 0;
    int chgRusConfig = 0;
    int wirelessPenSoc = 0;
    int wlsThirdPartitionInfo = 0;
    std::string uisohDebugInfo;
    std::map<int, std::string> chgConfig;
    std::map<int, std::string> usbEyeDiagram;
    bypass::Inputs bypass;
    int mmiChargingDisabled = 0;
};

ChargerState& state() {
    static ChargerState s;
    return s;
}

bool parseStrictInt(const std::string& raw, int* out) {
    if (raw.empty()) return false;
    size_t start = 0;
    while (start < raw.size() && std::isspace(static_cast<unsigned char>(raw[start]))) ++start;
    size_t endPos = raw.size();
    while (endPos > start && std::isspace(static_cast<unsigned char>(raw[endPos - 1]))) --endPos;
    if (start >= endPos) return false;
    std::string trimmed = raw.substr(start, endPos - start);
    char* end = nullptr;
    errno = 0;
    long v = std::strtol(trimmed.c_str(), &end, 10);
    if (errno != 0 || end == trimmed.c_str() || *end != '\0' || v < INT_MIN || v > INT_MAX) {
        return false;
    }
    *out = static_cast<int>(v);
    return true;
}

int readIntPath(const char* path) {
    if (path == nullptr || path[0] == '\0') return kReadError;
    int fd = open(path, O_RDONLY);
    if (fd < 0) return kReadError;
    char buf[32] = {0};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n < 0) return kIoError;
    buf[n] = '\0';
    int v = 0;
    if (!parseStrictInt(std::string(buf), &v)) return kReadError;
    return (v == kParseError) ? kReadError : v;
}

std::string readStringPath(const char* path) {
    if (path == nullptr || path[0] == '\0') return std::string();
    int fd = open(path, O_RDONLY);
    if (fd < 0) return std::string();
    char buf[256] = {0};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return std::string();
    buf[n] = '\0';
    size_t len = static_cast<size_t>(n);
    while (len > 0 && (buf[len - 1] == '\n' || buf[len - 1] == '\r')) {
        buf[--len] = '\0';
    }
    return std::string(buf, len);
}

bool writeStringPath(const char* path, const std::string& value) {
    if (path == nullptr || path[0] == '\0') return false;
    int fd = open(path, O_WRONLY);
    if (fd < 0) return false;
    ssize_t written = write(fd, value.c_str(), value.size());
    close(fd);
    return written == static_cast<ssize_t>(value.size());
}

int clamp0(int val) {
    return (val == kReadError || val == kIoError || val == kParseError) ? 0 : val;
}

const char* capacityNodePath() {
    const char* envPath = std::getenv("OPLUS_CHARGER_CAPACITY_PATH");
    if (envPath != nullptr && envPath[0] != '\0') {
        return envPath;
    }
    return a52s::kBatteryCapacity;
}

const char* bypassNodePath() {
    const char* envPath = std::getenv("OPLUS_CHARGER_BYPASS_NODE");
    if (envPath != nullptr && envPath[0] != '\0') {
        return envPath;
    }
    return a52s::kBatterySlateMode;
}

const char* passThroughNodePath() {
    const char* envPath = std::getenv("OPLUS_CHARGER_PASSTHROUGH_NODE");
    if (envPath != nullptr && envPath[0] != '\0') {
        return envPath;
    }
    return a52s::kBatteryPassThrough;
}

void appendInt(std::string* out, const char* key, int value) {
    char line[256];
    std::snprintf(line, sizeof(line), "%s=%d\n", key, value);
    out->append(line);
}

void appendString(std::string* out, const char* key, const std::string& value) {
    out->append(key);
    out->append("=");
    out->append(value);
    out->append("\n");
}

int toExternalChargeTechnology(int internalTech) {
    switch (internalTech) {
        case CHG_TECH_SVOOC:
            return 3;
        case CHG_TECH_VOOC:
            return 2;
        case CHG_TECH_PD:
        case CHG_TECH_QC:
        case CHG_TECH_PPS:
        case CHG_TECH_UFCS:
            return 1;
        case CHG_TECH_UNKNOWN:
        default:
            return 0;
    }
}

bool isSupportedChgFuncFlag(int flag) {
    switch (flag) {
        case 0:   // GET_UI_CHG_ICON_TYPE
        case 1:   // GET_UI_POWER_VALUE
        case 2:   // GET_DEVICE_POWER_VALUE
        case 3:   // GET_ADAPTER_POWER_VALUE
        case 4:   // GET_CPA_POWER_VALUE
        case 5:   // SET_CHG_UP_LIMIT_VALUE
        case 6:   // IS_SUPPORT_SINGLE_HYPER_SPEED
        case 7:   // GET_BATT_EXPANSION_STATE
        case 8:   // IS_SUPPORT_ECO_DESIGN
        case 14:  // SET_CHG_UP_LIMIT_STATE
        case 20:  // GET_BATT_UI_CYCLE_COUNT
        case 21:  // GET_BATTERY_TYPE
        case 24:  // GET_CHG_BYPASS_STATUS
        case 25:  // SET_CHG_BYPASS
        case 26:  // GET_RX_DISABLE_STATUS
        case 29:  // GET_CHARGER_INFO
        case 30:  // GET_CHARGER_INFO_UPDATE
        case 31:  // CHECK_FLAG_SUPPORT
            return true;
        default:
            return false;
    }
}

int readChargeTimeRemainingMinutes() {
    std::string status = readStringPath(a52s::kBatteryStatus);
    if (status != "Charging") {
        // Verified in donor ChargerInfo lambda (fn_00197bcc): returns uint32 0 when
        // not charging or time_to_full_now <= 0 (never -1).
        return 0;
    }
    int sec = readIntPath(a52s::kBatteryTimeToFullNow);
    if (sec == kReadError || sec == kIoError || sec <= 0) {
        return 0;
    }
    // Verified in donor ChargerInfo lambda (fn_00197bcc): ceil(seconds / 60).
    return (sec + 59) / 60;
}

bool isPowerOnline() {
    int ac = clamp0(readIntPath(a52s::kAcOnline));
    int usb = clamp0(readIntPath(a52s::kUsbOnline));
    int wls = clamp0(readIntPath(a52s::kWirelessOnline));
    return (ac > 0 || usb > 0 || wls > 0);
}

int bypassChargeStatus() {
    int value = readIntPath(bypassNodePath());
    if (value == kReadError || value == kIoError) {
        return isBypassPropEnabled() ? 1 : 0;
    }
    return (value != 0) ? 1 : 0;
}

bool bypassChargeSupported() {
    return access(bypassNodePath(), F_OK) == 0;
}

bool hasActiveBypassPolicy() {
    std::lock_guard<std::mutex> lock(state().mu);
    const bypass::Inputs& in = state().bypass;
    return in.gameSwitch == 1 || in.upLimitEnabled == 1 || state().mmiChargingDisabled != 0;
}

int applyBypassPolicy(bool force) {
    bool anyRequest = false;
    int value = 0;
    bool gameActive = false;
    {
        std::lock_guard<std::mutex> lock(state().mu);
        bypass::Inputs& in = state().bypass;
        in.capacity = readIntPath(capacityNodePath());
        anyRequest = bypass::decide(in, &value);
        if (state().mmiChargingDisabled != 0) {
            anyRequest = true;
            value = 1;
        }
        gameActive = (in.gameSwitch == 1 && value == 1);
    }
    if (!anyRequest && !force) {
        return -1;
    }
    const char* bypassPath = bypassNodePath();
    int currentNode = readIntPath(bypassPath);
    if (force || currentNode == kReadError || currentNode == kIoError ||
        (currentNode != 0) != (value != 0)) {
        const std::string nodeVal = std::to_string(value);
        writeStringPath(bypassPath, nodeVal);
    }

    // On Samsung A52s with PCA9468 PPS direct charging active, also mirror
    // GameSpace bypass into pass_through; clear pass_through whenever GameSpace
    // bypass is not active (even if an 80% charge limit keeps batt_slate_mode=1).
    if (gameActive && clamp0(readIntPath(a52s::kBatteryDirectChargingStatus)) > 0) {
        writeStringPath(passThroughNodePath(), "1");
    } else {
        int currentPt = readIntPath(passThroughNodePath());
        if (force || (currentPt != kReadError && currentPt != kIoError && currentPt != 0)) {
            writeStringPath(passThroughNodePath(), "0");
        }
    }
    return value;
}

}  // namespace

// ---------------------------------------------------------------------------
// Charger life cycle & Treble-clean power_supply uevent monitor
// ---------------------------------------------------------------------------

Charger::Charger() {
    mFastCharge.reset(new FastChargeDetector());
    mRunning.store(false);
    mMonitorThread = 0;
    mWakeFd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
}

Charger::~Charger() {
    if (mRunning.load()) {
        mRunning.store(false);
        wakeMonitor();
        if (mMonitorThread != 0) {
            pthread_join(mMonitorThread, nullptr);
            mMonitorThread = 0;
        }
    }
    if (mWakeFd >= 0) {
        close(mWakeFd);
        mWakeFd = -1;
    }
    mFastCharge.reset();
}

void Charger::wakeMonitor() {
    if (mWakeFd >= 0) {
        uint64_t one = 1;
        ssize_t ignored = write(mWakeFd, &one, sizeof(one));
        (void)ignored;
    }
}

void* Charger::monitorThreadFunc(void* arg) {
    auto* self = static_cast<Charger*>(arg);
    self->runMonitorLoop();
    return nullptr;
}

void Charger::runMonitorLoop() {
    // Silent bypass/charge-limit poll cadence (only reads capacity & batt_slate_mode,
    // which emit zero dmesg output) vs relaxed idle cadence (netlink uevents wake
    // immediately on real power_supply changes).
    static constexpr int kBypassPollMs = 1000;
    static constexpr int kIdlePollMs = 5000;
    static constexpr char kPowerSupplyTag[] = "SUBSYSTEM=power_supply";

    int lastOnline = isPowerOnline() ? 1 : 0;
    std::string lastStatus = readStringPath(a52s::kBatteryStatus);
    int lastWatts = mFastCharge ? mFastCharge->getPowerWatts() : 0;
    int lastCapacity = -1;
    int lastBypassProp = isBypassPropEnabled() ? 1 : 0;
    int lastBypassNode = -1;
    if (lastBypassProp == 1) {
        {
            std::lock_guard<std::mutex> lock(state().mu);
            state().bypass.gameSwitch = 1;
        }
        int applied = applyBypassPolicy(true);
        if (applied >= 0) {
            lastBypassNode = applied;
        }
    }

    int ueventFd = socket(PF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK,
                          NETLINK_KOBJECT_UEVENT);
    if (ueventFd >= 0) {
        struct sockaddr_nl sa;
        std::memset(&sa, 0, sizeof(sa));
        sa.nl_family = AF_NETLINK;
        sa.nl_groups = 1;
        if (bind(ueventFd, reinterpret_cast<struct sockaddr*>(&sa), sizeof(sa)) < 0) {
            close(ueventFd);
            ueventFd = -1;
        }
    }

    while (mRunning.load(std::memory_order_relaxed)) {
        const bool bypassActive = hasActiveBypassPolicy();
        const int pollTimeoutMs = bypassActive ? kBypassPollMs : kIdlePollMs;
        bool gotPowerSupplyUevent = false;

        struct pollfd pfds[2];
        nfds_t nfds = 0;
        int ueventIdx = -1;
        int wakeIdx = -1;
        if (ueventFd >= 0) {
            ueventIdx = static_cast<int>(nfds);
            pfds[nfds].fd = ueventFd;
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            ++nfds;
        }
        if (mWakeFd >= 0) {
            wakeIdx = static_cast<int>(nfds);
            pfds[nfds].fd = mWakeFd;
            pfds[nfds].events = POLLIN;
            pfds[nfds].revents = 0;
            ++nfds;
        }

        if (nfds > 0) {
            int ret = poll(pfds, nfds, pollTimeoutMs);
            if (ret > 0) {
                if (ueventIdx >= 0 && (pfds[ueventIdx].revents & POLLIN)) {
                    char buf[2048];
                    ssize_t n = 0;
                    while ((n = recv(ueventFd, buf, sizeof(buf), MSG_DONTWAIT)) > 0) {
                        if (memmem(buf, static_cast<size_t>(n),
                                   kPowerSupplyTag, sizeof(kPowerSupplyTag) - 1) != nullptr) {
                            gotPowerSupplyUevent = true;
                        }
                    }
                }
                if (wakeIdx >= 0 && (pfds[wakeIdx].revents & POLLIN)) {
                    uint64_t val = 0;
                    while (read(mWakeFd, &val, sizeof(val)) > 0) {
                    }
                }
            }
        } else {
            usleep(static_cast<useconds_t>(pollTimeoutMs) * 1000U);
        }

        if (!mRunning.load(std::memory_order_relaxed)) {
            break;
        }

        int bypassProp = isBypassPropEnabled() ? 1 : 0;
        if (bypassProp != lastBypassProp) {
            lastBypassProp = bypassProp;
            {
                std::lock_guard<std::mutex> lock(state().mu);
                // Only drive gameSwitch from the vendor prop; never clobber
                // Battery Settings' independent upLimitEnabled state.
                state().bypass.gameSwitch = bypassProp;
            }
            int applied = applyBypassPolicy(true);
            if (applied >= 0) {
                lastBypassNode = applied;
            }
        }

        // Only poll capacity & bypass node when a bypass/charge-limit/MMI policy
        // is actually active (these nodes are silent in dmesg).
        if (hasActiveBypassPolicy()) {
            int capacity = readIntPath(capacityNodePath());
            int liveNode = readIntPath(bypassNodePath());
            bool capChanged = (capacity != kReadError && capacity != kIoError &&
                               capacity != lastCapacity);
            bool nodeDiverged = (liveNode != kReadError && liveNode != kIoError &&
                                 liveNode != lastBypassNode);
            if (capChanged || nodeDiverged) {
                if (capacity != kReadError && capacity != kIoError) {
                    lastCapacity = capacity;
                }
                int applied = applyBypassPolicy(false);
                if (applied >= 0) {
                    lastBypassNode = applied;
                }
            }
        } else {
            lastCapacity = -1;
            lastBypassNode = -1;
        }

        // Check silent online/status nodes; ONLY invoke mFastCharge->refresh()
        // on real SUBSYSTEM=power_supply uevents or online/status transitions
        // (never on bare poll timeouts, which previously spammed Samsung
        // sec_battery's sec_bat_show_attrs into dmesg every 500ms).
        int online = isPowerOnline() ? 1 : 0;
        std::string status = readStringPath(a52s::kBatteryStatus);
        if (gotPowerSupplyUevent || online != lastOnline || status != lastStatus) {
            if (mFastCharge) {
                mFastCharge->refresh();
            }
            int watts = mFastCharge ? mFastCharge->getPowerWatts() : 0;
            if (watts != lastWatts || online != lastOnline || status != lastStatus) {
                if (rianixia_debug::debug_enabled()) {
                    __android_log_print(ANDROID_LOG_INFO, kLogTag,
                                        "Power change: watts=%d->%d online=%d->%d status=%s->%s",
                                        lastWatts, watts, lastOnline, online,
                                        lastStatus.c_str(), status.c_str());
                }
                lastWatts = watts;
                lastOnline = online;
                lastStatus = status;
            }
        }
    }

    if (ueventFd >= 0) {
        close(ueventFd);
    }
}

void Charger::start() {
    if (!mRunning.exchange(true)) {
        pthread_create(&mMonitorThread, nullptr, &Charger::monitorThreadFunc, this);
    }
}

// ---------------------------------------------------------------------------
// Fast charge (A52s 15W AFC / 25W PPS Super Fast Charging)
// ---------------------------------------------------------------------------

::ndk::ScopedAStatus Charger::getFastCharge(int* _out) {
    if (mFastCharge) {
        mFastCharge->refreshIfStale();
    }
    *_out = mFastCharge ? mFastCharge->getFastCharge() : 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyFastChgType(int* _out) {
    if (mFastCharge) {
        mFastCharge->refreshIfStale();
    }
    *_out = mFastCharge ? mFastCharge->getFastChgType() : CHG_TECH_UNKNOWN;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPsyChargeTech(int* _out) {
    if (mFastCharge) {
        mFastCharge->refreshIfStale();
    }
    *_out = mFastCharge ? toExternalChargeTechnology(mFastCharge->getChargeTechnology()) : 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getBattVoocChgIng(int* _out) {
    if (mFastCharge) {
        mFastCharge->refreshIfStale();
    }
    *_out = (mFastCharge && mFastCharge->getChargeTechnology() == CHG_TECH_SVOOC) ? 1 : 0;
    return ::ndk::ScopedAStatus::ok();
}

// ---------------------------------------------------------------------------
// Member state & MMI charging control
// ---------------------------------------------------------------------------

::ndk::ScopedAStatus Charger::getCustomSelectChgMode(int* _out) {
    std::lock_guard<std::mutex> lock(state().mu);
    *_out = state().customSelectChgMode;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setCustomSelectChgMode(int arg0, bool arg1, int* _out) {
    std::lock_guard<std::mutex> lock(state().mu);
    state().customSelectChgMode = arg1 ? arg0 : 0;
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setPsyMmiChgEn(const std::string& value0, int* _out) {
    int enable = -1;
    if (value0 == "1" || value0 == "true") {
        enable = 1;
    } else if (value0 == "0" || value0 == "false") {
        enable = 0;
    } else {
        int parsed = 0;
        if (parseStrictInt(value0, &parsed) && (parsed == 0 || parsed == 1)) {
            enable = parsed;
        }
    }
    if (enable < 0) {
        *_out = -1;
        return ::ndk::ScopedAStatus::ok();
    }
    {
        std::lock_guard<std::mutex> lock(state().mu);
        state().mmiChargingDisabled = (enable == 0) ? 1 : 0;
    }
    applyBypassPolicy(true);
    wakeMonitor();
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getSmartChgMode(int* _out) {
    std::lock_guard<std::mutex> lock(state().mu);
    *_out = state().smartChgMode;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setSmartChgMode(const std::string& value0, int* _out) {
    // Never write to /sys/class/power_supply/battery/current_now (read-only on A52s).
    int mode = 0;
    if (!parseStrictInt(value0, &mode)) {
        *_out = -1;
        return ::ndk::ScopedAStatus::ok();
    }
    {
        std::lock_guard<std::mutex> lock(state().mu);
        state().smartChgMode = mode;
    }
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getChargingModeInGsmCall(int* _out) {
    std::lock_guard<std::mutex> lock(state().mu);
    *_out = state().gsmCallMode;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setChargingModeInGsmCall(const std::string& value0, int* _out) {
    int mode = 0;
    if (!parseStrictInt(value0, &mode)) {
        *_out = -1;
        return ::ndk::ScopedAStatus::ok();
    }
    {
        std::lock_guard<std::mutex> lock(state().mu);
        state().gsmCallMode = mode;
    }
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getBccExpStatus(int* _out) {
    std::lock_guard<std::mutex> lock(state().mu);
    *_out = state().bccExpStatus;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setChgStatusToBcc(int arg0, int* _out) {
    std::lock_guard<std::mutex> lock(state().mu);
    state().bccExpStatus = arg0;
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getBmsHeatingStatus(int* _out) {
    std::lock_guard<std::mutex> lock(state().mu);
    *_out = state().bmsHeatingStatus;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getBmsHeatingRunningStatus(std::string* _out) {
    int v = 0;
    {
        std::lock_guard<std::mutex> lock(state().mu);
        v = state().bmsHeatingRunningStatus;
    }
    _out->clear();
    appendInt(_out, "bms_heating_running_status", v);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::chgExchangeMesgInit(int* _out) {
    std::lock_guard<std::mutex> lock(state().mu);
    state().chgExchangeMesgInit = 1;
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::chgExchangeSohMesgInit(int* _out) {
    std::lock_guard<std::mutex> lock(state().mu);
    state().chgExchangeSohMesgInit = 1;
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::notifyScreenStatus(int arg0, int* _out) {
    {
        std::lock_guard<std::mutex> lock(state().mu);
        state().screenStatus = arg0;
    }
    if (arg0 == 1 && mFastCharge) {
        mFastCharge->refreshIfStale();
    }
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setChgRusConfig(const std::string& arg0, int* _out) {
    int parsed = 0;
    parseStrictInt(arg0, &parsed);
    std::lock_guard<std::mutex> lock(state().mu);
    state().chgRusConfig = parsed;
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setWlsThirdPartitionInfo(const std::string& arg0, int* _out) {
    int parsed = 0;
    parseStrictInt(arg0, &parsed);
    std::lock_guard<std::mutex> lock(state().mu);
    state().wlsThirdPartitionInfo = parsed;
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

// ---------------------------------------------------------------------------
// SOH (State of Health) — backed by A52s /sys/class/power_supply/battery/fg_asoc
// ---------------------------------------------------------------------------

::ndk::ScopedAStatus Charger::getUIsohValue(int* _out) {
    int soh = readIntPath(a52s::kBatteryFgAsoc);
    if (soh <= 0 || soh > 100 || soh == kReadError || soh == kIoError) {
        std::lock_guard<std::mutex> lock(state().mu);
        soh = (state().uiSohValue > 0 && state().uiSohValue <= 100) ? state().uiSohValue : 100;
    }
    *_out = soh;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::updateUiSohToPartion(int* _out) {
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setUisohDebugInfo(const std::string& arg0, int* _out) {
    std::lock_guard<std::mutex> lock(state().mu);
    state().uisohDebugInfo = arg0;
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getUisohDebugParameterInfo(std::string* _out) {
    std::string v;
    {
        std::lock_guard<std::mutex> lock(state().mu);
        v = state().uisohDebugInfo;
    }
    _out->clear();
    appendString(_out, "uisoh_debug_info", v);
    return ::ndk::ScopedAStatus::ok();
}

// ---------------------------------------------------------------------------
// Real 0.01% UI SOC decimal backed by A52s batt_read_raw_soc (e.g. 9290 -> 92.90%)
// ---------------------------------------------------------------------------

::ndk::ScopedAStatus Charger::healthd_update_ui_soc_decimal(std::string* _out) {
    int capacity = readIntPath(a52s::kBatteryCapacity);
    if (capacity < 0 || capacity > 100 || capacity == kReadError || capacity == kIoError) {
        capacity = 50;
    }

    int rawSoc = readIntPath(a52s::kBatteryRawSoc);
    std::string status = readStringPath(a52s::kBatteryStatus);
    bool charging = (status == "Charging") && isPowerOnline();

    if (!charging || capacity >= 100 || rawSoc == kReadError || rawSoc == kIoError ||
        rawSoc < 0 || rawSoc > 10000) {
        int val = capacity * 100;
        *_out = std::to_string(val) + "," + std::to_string(val);
        return ::ndk::ScopedAStatus::ok();
    }

    // Keep decimal aligned with integer capacity band [capacity*100, capacity*100 + 99].
    int lo = capacity * 100;
    int hi = capacity * 100 + 99;
    int clamped = std::clamp(rawSoc, lo, hi);
    int next = std::min(clamped + 1, hi);
    *_out = std::to_string(clamped) + "," + std::to_string(next);
    return ::ndk::ScopedAStatus::ok();
}

// ---------------------------------------------------------------------------
// /dev/oplus_chg & nightstandby (OPlus-only kernel nodes -> clean sentinels)
// ---------------------------------------------------------------------------

::ndk::ScopedAStatus Charger::getChargerControl(std::string* _out) {
    int fd = open("/dev/oplus_chg", O_RDONLY);
    if (fd < 0) {
        _out->clear();
        return ::ndk::ScopedAStatus::ok();
    }
    char buf[256] = {0};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) {
        _out->clear();
        return ::ndk::ScopedAStatus::ok();
    }
    buf[n] = '\0';
    _out->assign(buf);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setChargerControl(const std::string& arg0, int* _out) {
    if (arg0.empty() || arg0.size() > 16) {
        *_out = -1;
        return ::ndk::ScopedAStatus::ok();
    }
    int fd = open("/dev/oplus_chg", O_WRONLY);
    if (fd < 0) {
        *_out = kReadError;
        return ::ndk::ScopedAStatus::ok();
    }
    ssize_t written = write(fd, arg0.c_str(), arg0.size());
    close(fd);
    *_out = (written < 0) ? kWriteError : static_cast<int>(written);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::nightstandby(int arg0, int* _out) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%d", arg0);
    size_t len = std::strlen(buf);
    int fd = open("/sys/class/power_supply/battery/soc_ajust", O_WRONLY);
    if (fd < 0) {
        fd = open("/sys/class/oplus_chg/battery/soc_ajust", O_WRONLY);
        if (fd < 0) {
            *_out = kReadError;
            return ::ndk::ScopedAStatus::ok();
        }
    }
    ssize_t written = write(fd, buf, len + 1);
    close(fd);
    *_out = (written < 0) ? kWriteError : static_cast<int>(written);
    return ::ndk::ScopedAStatus::ok();
}

// ---------------------------------------------------------------------------
// ColorOS 17 V12 Charger Config (getChgConfig / setChgConfig)
//
// Verified against ColorOS 17 vendor.oplus.hardware.charger-V12-service:
//   flag 29/30 -> 19-key {"Update":{...}} JSON batch
//   flag 31    -> checkFlagSupport: "0" if supported, "-1" if unsupported/invalid
//   flag 24/25 -> bypass charge live state (callname=1) / support code (3)
//   flag 5/14  -> charge upper-limit value & enable state
// ---------------------------------------------------------------------------

::ndk::ScopedAStatus Charger::getChgConfig(int arg0, const std::string& value1,
                                           int arg2, std::string* _out) {
    switch (arg0) {
        case 0:  // GET_UI_CHG_ICON_TYPE
            if (mFastCharge) mFastCharge->refreshIfStale();
            *_out = std::to_string(mFastCharge
                    ? toExternalChargeTechnology(mFastCharge->getChargeTechnology())
                    : 0);
            return ::ndk::ScopedAStatus::ok();
        case 1:  // GET_UI_POWER_VALUE
        case 3:  // GET_ADAPTER_POWER_VALUE
        case 4:  // GET_CPA_POWER_VALUE
            if (mFastCharge) mFastCharge->refreshIfStale();
            *_out = std::to_string(mFastCharge ? mFastCharge->getPowerWatts() : 0);
            return ::ndk::ScopedAStatus::ok();
        case 2:  // GET_DEVICE_POWER_VALUE
            *_out = std::to_string(kDeviceMaxWatts);
            return ::ndk::ScopedAStatus::ok();
        case 6:  // IS_SUPPORT_SINGLE_HYPER_SPEED
            if (mFastCharge) mFastCharge->refreshIfStale();
            *_out = std::to_string(mFastCharge ? mFastCharge->getFastCharge() : 0);
            return ::ndk::ScopedAStatus::ok();
        case 7:  // GET_BATT_EXPANSION_STATE
        case 8:  // IS_SUPPORT_ECO_DESIGN
        case 26: // GET_RX_DISABLE_STATUS
        case 44: // GET_POWERBANK_STATUS
        case 46: // GET_WLS_POWERBANK_STATUS
            *_out = "0";
            return ::ndk::ScopedAStatus::ok();
        case 20: {  // GET_BATT_UI_CYCLE_COUNT
            int cc = 0;
            getPsyBatteryCC(&cc);
            *_out = std::to_string(std::max(0, cc));
            return ::ndk::ScopedAStatus::ok();
        }
        case 21: {  // GET_BATTERY_TYPE
            std::string tech = readStringPath(a52s::kBatteryTechnology);
            *_out = tech.empty() ? "Li-ion" : tech;
            return ::ndk::ScopedAStatus::ok();
        }
        case 24:  // GET_CHG_BYPASS_STATUS
        case 25:  // SET_CHG_BYPASS
            if (arg2 == 1) {
                *_out = std::to_string(bypassChargeStatus());
            } else {
                *_out = bypassChargeSupported() ? "3" : "0";
            }
            return ::ndk::ScopedAStatus::ok();
        case 29:  // GET_CHARGER_INFO
        case 30: {  // GET_CHARGER_INFO_UPDATE — exact 19-key ColorOS 17 Update JSON
            if (mFastCharge) {
                mFastCharge->refreshIfStale();
            }
            int batteryRm = 0;
            int batteryFcc = 0;
            int otgOnline = 0;
            int usbStatus = 0;
            int ppsCharging = 0;
            int bmsStatus = 0;
            getPsyBatteryRm(&batteryRm);
            getPsyBatteryFcc(&batteryFcc);
            getPsyOtgOnline(&otgOnline);
            getPsyUsbStatus(&usbStatus);
            getBattPPSChgIng(&ppsCharging);
            getBmsHeatingStatus(&bmsStatus);

            int watts = mFastCharge ? mFastCharge->getPowerWatts() : 0;
            int fastCharge = mFastCharge ? mFastCharge->getFastCharge() : 0;
            int uiIconType = mFastCharge
                    ? toExternalChargeTechnology(mFastCharge->getChargeTechnology())
                    : 0;
            int ppsPower = (ppsCharging > 0) ? watts : 0;
            int isSupportSpeed = (watts > 0) ? 1 : 0;
            int bypassStatus = bypassChargeStatus();
            int ttfMin = readChargeTimeRemainingMinutes();

            char json[1024];
            std::snprintf(
                    json, sizeof(json),
                    "{\"Update\":{"
                    "\"notifyCode\":0,"
                    "\"batteryRm\":%d,"
                    "\"shortCHwStatus\":0,"
                    "\"shortIcOtpStatus\":0,"
                    "\"otgOnline\":%d,"
                    "\"usbStatus\":%d,"
                    "\"ppsCharging\":%d,"
                    "\"ppsChargePower\":%d,"
                    "\"fastCharge\":%d,"
                    "\"enableTx\":\"disable\","
                    "\"wlsAdapterPower\":0,"
                    "\"bmsStatus\":%d,"
                    "\"uiIconType\":%d,"
                    "\"uiPower\":%d,"
                    "\"cpaPower\":%d,"
                    "\"isSupportSpeedCharge\":%d,"
                    "\"bypassChgStatus\":%d,"
                    "\"chargeTimeRemaining\":%d,"
                    "\"batteryFcc\":%d"
                    "}}",
                    clamp0(batteryRm), otgOnline, usbStatus, ppsCharging, ppsPower,
                    fastCharge, bmsStatus, uiIconType, watts, watts, isSupportSpeed,
                    bypassStatus, ttfMin, clamp0(batteryFcc));
            *_out = json;
            return ::ndk::ScopedAStatus::ok();
        }
        case 31: {  // CHECK_FLAG_SUPPORT (verified in donor fn_00154df0)
            int queryFlag = -1;
            if (!parseStrictInt(value1, &queryFlag)) {
                *_out = "-1";
                return ::ndk::ScopedAStatus::ok();
            }
            *_out = isSupportedChgFuncFlag(queryFlag) ? "0" : "-1";
            return ::ndk::ScopedAStatus::ok();
        }
        case 45:  // GET_WLS_POWERBANK_INFO
            _out->clear();
            return ::ndk::ScopedAStatus::ok();
        default:
            *_out = "0";
            return ::ndk::ScopedAStatus::ok();
    }
}

::ndk::ScopedAStatus Charger::setChgConfig(int arg0, const std::string& value1,
                                           int /*arg2*/, int* _out) {
    {
        std::lock_guard<std::mutex> lock(state().mu);
        state().chgConfig[arg0] = value1;
    }
    switch (arg0) {
        case 24:
        case 25: {
            int targetPercent = 0;
            int sw = bypass::parseGameToggle(value1, &targetPercent);
            if (sw < 0) {
                break;
            }
            {
                std::lock_guard<std::mutex> lock(state().mu);
                state().bypass.gameSwitch = sw;
                state().bypass.gameTargetPercent = targetPercent;
            }
            applyBypassPolicy(true);
            wakeMonitor();
            break;
        }
        case 5:
        case 14: {
            int st = -1;
            int percent = 0;
            bypass::parseUpLimit(value1, &st, &percent);
            {
                std::lock_guard<std::mutex> lock(state().mu);
                if (st >= 0) {
                    state().bypass.upLimitEnabled = st;
                }
                if (percent > 0) {
                    state().bypass.upLimitPercent = percent;
                }
            }
            applyBypassPolicy(false);
            wakeMonitor();
            break;
        }
        default:
            break;
    }
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

// ---------------------------------------------------------------------------
// USB eye diagram (in-memory state; no hardware eye-diagram sysfs on A52s)
// ---------------------------------------------------------------------------

::ndk::ScopedAStatus Charger::setUsbEyeDiagram(int arg0, const std::string& value1,
                                               bool /*enable2*/, int* _out) {
    std::lock_guard<std::mutex> lock(state().mu);
    state().usbEyeDiagram[arg0] = value1;
    *_out = 0;
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getUsbCurrentEyeDiagram(int arg0, std::string* _out) {
    std::lock_guard<std::mutex> lock(state().mu);
    auto it = state().usbEyeDiagram.find(arg0);
    *_out = (it == state().usbEyeDiagram.end()) ? std::string() : it->second;
    return ::ndk::ScopedAStatus::ok();
}

// ---------------------------------------------------------------------------
// ColorOS 17 V12 New Methods (Transactions 131-134)
// Reverse-engineered from .Ace-6 vendor.oplus.hardware.charger-V12-service
// ---------------------------------------------------------------------------

::ndk::ScopedAStatus Charger::queryRgcpHboostInfo(std::string* _out) {
    // Donor (0x00156db0) formats boost_ic_type / boost_vph_power / boost_deviceid /
    // boost_vbat / boost_cv (omitting registers= when boost_registers cannot be read).
    // A52s has no OPlus RGCP/HBoost IC, so report boost_ic_type=-1 and real vbat in mV.
    int vbatUv = readIntPath(a52s::kBatteryVoltageNow);
    int vbatMv = (vbatUv != kReadError && vbatUv != kIoError && vbatUv > 0)
            ? (vbatUv / 1000)
            : 0;
    _out->clear();
    appendInt(_out, "boost_ic_type", -1);
    appendInt(_out, "boost_vph_power", vbatMv);
    appendInt(_out, "boost_deviceid", -1);
    appendInt(_out, "boost_vbat", vbatMv);
    appendInt(_out, "boost_cv", 0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::setCV(int arg0, int /*arg1*/, std::string* _out) {
    // Donor (0x00157140) validates cv_value in [2500, 5000] mV and writes
    // /sys/class/oplus_chg/common/boost_cv, returning "OK" on write success
    // and "FAIL" on range error or write failure. A52s has no OPlus boost IC;
    // never touch Ace 6 SD8 Elite CPU sysfs settings.
    if (arg0 < 2500 || arg0 > 5000) {
        *_out = "FAIL";
        return ::ndk::ScopedAStatus::ok();
    }
    std::string buf = std::to_string(arg0);
    bool ok = writeStringPath("/sys/class/oplus_chg/common/boost_cv", buf);
    *_out = ok ? "OK" : "FAIL";
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getDeepSleepClustersSleepWake(std::string* _out) {
    // Donor (0x00156558) returns "" when OPlus DtAi DeepSleep subsystem is absent.
    _out->clear();
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getPowerbankInfo(const std::string& value0, int arg1,
                                               std::string* _out) {
    // Donor (0x00155034 / getPowerbankInfoCFG):
    //   - empty type or callname not in {1, 2} -> "-1"
    //   - type must be one of {"update", "fixed", "dynamic", "abnormal"}
    //   - reads /sys/class/oplus_chg/common/powerbank_* (absent on A52s -> "-1")
    if (value0.empty() || (arg1 != 1 && arg1 != 2)) {
        *_out = "-1";
        return ::ndk::ScopedAStatus::ok();
    }
    if (value0 == "update") {
        bool ok = writeStringPath("/sys/class/oplus_chg/common/powerbank_update_action",
                                  std::to_string(arg1));
        *_out = ok ? "0" : "-1";
        return ::ndk::ScopedAStatus::ok();
    }
    const char* path = nullptr;
    if (value0 == "fixed") {
        path = "/sys/class/oplus_chg/common/powerbank_fixed_msg";
    } else if (value0 == "dynamic") {
        path = "/sys/class/oplus_chg/common/powerbank_dynamic_msg";
    } else if (value0 == "abnormal") {
        path = "/sys/class/oplus_chg/common/powerbank_abnormal_msg";
    } else {
        *_out = "-1";
        return ::ndk::ScopedAStatus::ok();
    }
    std::string val = readStringPath(path);
    *_out = val.empty() ? "-1" : val;
    return ::ndk::ScopedAStatus::ok();
}

// ---------------------------------------------------------------------------
// Test kit
// ---------------------------------------------------------------------------

::ndk::ScopedAStatus Charger::testKitGetFeatureNum(int* _out) {
    KernelTest kit;
    unsigned int num = 0;
    if (kit.open() == 0 && kit.getFeatureNum(&num) == 0) {
        *_out = static_cast<int>(num);
    } else {
        *_out = -1;
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::testKitGetFeatureList(std::string* _out) {
    KernelTest kit;
    std::string list;
    if (kit.open() == 0 && kit.getFeatureList(&list) == 0) {
        *_out = list;
    } else {
        _out->clear();
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::testKitGetFeatureName(int arg0, std::string* _out) {
    KernelTest kit;
    std::string name;
    if (kit.open() == 0 && kit.getName(static_cast<unsigned int>(arg0), &name) == 0) {
        *_out = name;
    } else {
        _out->clear();
    }
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::testKitFeatureTest(
        int arg0,
        ::aidl::vendor::oplus::hardware::charger::testKitFeatureTestResult* _out) {
    KernelTest kit;
    std::string result;
    int rc = kit.open();
    if (rc == 0) {
        rc = kit.runTest(static_cast<unsigned int>(arg0), &result);
    }
    _out->str = result;
    _out->ret = rc;
    return ::ndk::ScopedAStatus::ok();
}

// ---------------------------------------------------------------------------
// Diagnostic dumps (strictly A52s SM7325 nodes)
// ---------------------------------------------------------------------------

::ndk::ScopedAStatus Charger::queryChargeInfo(std::string* _out) {
    if (mFastCharge) {
        mFastCharge->refreshIfStale();
    }
    _out->clear();

    int bccExp = 0;
    {
        std::lock_guard<std::mutex> lock(state().mu);
        bccExp = state().bccExpStatus;
    }
    int inputCurr = 0;
    int ppsIng = 0;
    int voocIng = 0;
    int uisoh = 100;
    int auth = 1;
    getPsyInputCurrent(&inputCurr);
    getBattPPSChgIng(&ppsIng);
    getBattVoocChgIng(&voocIng);
    getUIsohValue(&uisoh);
    getBattAuthenticate(&auth);

    int watts = mFastCharge ? mFastCharge->getPowerWatts() : 0;
    int tech = mFastCharge ? mFastCharge->getChargeTechnology() : CHG_TECH_UNKNOWN;
    int fastChg = mFastCharge ? mFastCharge->getFastCharge() : 0;
    int extTech = toExternalChargeTechnology(tech);

    appendInt(_out, "bcc_exp_status", bccExp);
    appendInt(_out, "battery_capacity", clamp0(readIntPath(a52s::kBatteryCapacity)));
    appendInt(_out, "battery_voltage_now", clamp0(readIntPath(a52s::kBatteryVoltageNow)));
    appendInt(_out, "battery_voltage_min", clamp0(readIntPath(a52s::kBatteryInbatVoltage)) * 1000);
    appendInt(_out, "battery_temp", clamp0(readIntPath(a52s::kBatteryTemp)));
    appendInt(_out, "battery_current_now", clamp0(readIntPath(a52s::kBatteryCurrentNow)));
    appendInt(_out, "battery_charge_now", clamp0(readIntPath(a52s::kBatteryChargeNow)));
    appendInt(_out, "battery_sub_current", clamp0(readIntPath(a52s::kBatteryCurrentAvg)));
    appendInt(_out, "usb_fast_chg_type", tech);
    appendInt(_out, "battery_voocchg_ing", voocIng);
    appendInt(_out, "battery_ppschg_ing", ppsIng);
    appendInt(_out, "battery_ppschg_power", (ppsIng > 0) ? watts : 0);
    appendInt(_out, "usb_input_current_now", inputCurr);
    appendInt(_out, "battery_short_ic_otp_status", 0);
    appendInt(_out, "battery_authenticate", auth);
    appendInt(_out, "battery_charge_technology", extTech);
    appendInt(_out, "battery_uisoh", uisoh);
    appendInt(_out, "parallel_chg_mos_status", 0);
    appendInt(_out, "wireless_current_now", 0);
    appendString(_out, "wireless_rx_version", "");
    appendString(_out, "wireless_tx_version", "");
    appendInt(_out, "wireless_idt_adc_test", 0);
    appendString(_out, "wireless_real_type", "");
    appendInt(_out, "wireless_charge_pump_en", 0);
    appendString(_out, "wireless_deviated", "");
    appendString(_out, "battery_status", readStringPath(a52s::kBatteryStatus));
    appendString(_out, "wireless_voltage_now", "0");
    appendString(_out, "battery_type_str", readStringPath(a52s::kBatteryTechnology));
    appendInt(_out, "fast_charge", fastChg);
    appendInt(_out, "charge_technology", tech);
    appendInt(_out, "chg_power_watts", watts);
    appendInt(_out, "pump_express", (mFastCharge && mFastCharge->isPumpEngaged()) ? 1 : 0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::queryWlsPencilInfo(std::string* _out) {
    _out->clear();
    appendString(_out, "ble_mac_addr", "");
    appendInt(_out, "ping_time", 0);
    appendInt(_out, "tx_status", 0);
    appendInt(_out, "tx_current", 0);
    appendInt(_out, "tx_voltage", 0);
    appendString(_out, "fw_version", "");
    appendInt(_out, "wireless_ic_id", 0);
    return ::ndk::ScopedAStatus::ok();
}

::ndk::ScopedAStatus Charger::getBccCsvData(std::string* _out) {
    _out->clear();
    int cd = 0;
    getChargerCoolDown(&cd);
    int cap = clamp0(readIntPath(a52s::kBatteryCapacity));
    appendInt(_out, "cool_down", cd);
    appendInt(_out, "chip_soc", cap);
    appendInt(_out, "capacity", cap);
    appendString(_out, "status", readStringPath(a52s::kBatteryStatus));
    return ::ndk::ScopedAStatus::ok();
}

}  // namespace charger
}  // namespace hardware
}  // namespace oplus
}  // namespace vendor
