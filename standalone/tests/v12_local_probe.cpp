// v12_local_probe.cpp - in-process ColorOS 17 V12 AIDL wire + live A52s 5G probe.
//
// Instantiates the real Charger BnCharger implementation in-process, wraps its
// AIBinder with ICharger::fromBinder(), and exercises:
//   1. Reserved built-ins: getInterfaceVersion (12) and getInterfaceHash
//      (868f0bbef40e886a9d0f2c16520c828858cc2980).
//   2. testKitFeatureTestResult wire field order (String str FIRST, int32 ret SECOND)
//      checked directly on an AParcel round-trip.
//   3. All 4 new ColorOS 17 V12 methods (txns 131..134) + boundary/invalid inputs.
//   4. getChgConfig flags 29/30 (19-key {"Update":{...}} JSON) and flag 31 handshake.
//   5. Live Samsung Galaxy A52s 5G read-only sysfs telemetry getters.
//   6. Strict input sanitization on mutators (invalid inputs must fail without
//      mutating live sysfs).
#include <android/binder_ibinder.h>
#include <android/binder_parcel.h>
#include <android/binder_parcel_utils.h>
#include <android/binder_process.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <string>
#include <linux/netlink.h>
#include <sys/socket.h>
#include <unistd.h>

#include "aidl/vendor/oplus/hardware/charger/ICharger.h"
#include "aidl/vendor/oplus/hardware/charger/testKitFeatureTestResult.h"
#include "charger/Charger.h"

namespace {

using aidl::vendor::oplus::hardware::charger::ICharger;
using aidl::vendor::oplus::hardware::charger::testKitFeatureTestResult;
using vendor::oplus::hardware::charger::Charger;

constexpr int32_t kExpectedVersion = 12;
constexpr const char* kExpectedHash = "868f0bbef40e886a9d0f2c16520c828858cc2980";

int gFailures = 0;

void checkBool(const char* name, bool ok, const char* detail = "") {
    if (ok) {
        printf("PASS  %-44s %s\n", name, detail);
    } else {
        printf("FAIL  %-44s %s\n", name, detail);
        ++gFailures;
    }
}

void checkInt(const char* name, int32_t expected, int32_t actual) {
    char buf[96];
    snprintf(buf, sizeof(buf), "got=%d expected=%d", actual, expected);
    checkBool(name, expected == actual, buf);
}

void checkStrEq(const char* name, const std::string& expected, const std::string& actual) {
    char buf[256];
    snprintf(buf, sizeof(buf), "got=\"%s\" expected=\"%s\"", actual.c_str(), expected.c_str());
    checkBool(name, expected == actual, buf);
}

void checkParcelableWireOrder() {
    testKitFeatureTestResult in;
    in.str = "cos17_order_check";
    in.ret = 42;

    AParcel* parcel = AParcel_create();
    if (parcel == nullptr) {
        checkBool("parcelable AParcel_create", false);
        return;
    }

    binder_status_t wst = in.writeToParcel(parcel);
    checkBool("testKitFeatureTestResult writeToParcel", wst == STATUS_OK);

    AParcel_setDataPosition(parcel, 0);
    int32_t parcelableSize = 0;
    bool okSize = (AParcel_readInt32(parcel, &parcelableSize) == STATUS_OK) && parcelableSize > 0;
    checkBool("parcelable header size > 0", okSize);

    // Donor ColorOS 17 V12-ndk.so & V12-java.jar serialize String str FIRST,
    // int32 ret SECOND. Read raw fields in that exact order to verify ABI.
    std::string rawStr;
    int32_t rawRet = -1;
    bool okStr = (ndk::AParcel_readString(parcel, &rawStr) == STATUS_OK);
    bool okRet = (AParcel_readInt32(parcel, &rawRet) == STATUS_OK);
    checkBool("raw wire field[0] is String str", okStr && rawStr == "cos17_order_check",
              rawStr.c_str());
    checkBool("raw wire field[1] is int32 ret", okRet && rawRet == 42);

    // Also verify readFromParcel round-trip.
    AParcel_setDataPosition(parcel, 0);
    testKitFeatureTestResult out;
    binder_status_t rst = out.readFromParcel(parcel);
    checkBool("testKitFeatureTestResult readFromParcel",
              rst == STATUS_OK && out.str == "cos17_order_check" && out.ret == 42);

    AParcel_delete(parcel);
}

}  // namespace

int main() {
    ABinderProcess_setThreadPoolMaxThreadCount(0);

    printf("== 1. Parcelable wire layout ==\n");
    checkParcelableWireOrder();

    printf("\n== 2. Instantiate Charger BnCharger & verify V12 identity ==\n");
    auto impl = ndk::SharedRefBase::make<Charger>();
    ndk::SpAIBinder binder = impl->asBinder();
    checkBool("impl->asBinder() non-null", binder.get() != nullptr);

    std::shared_ptr<ICharger> client = ICharger::fromBinder(binder);
    checkBool("ICharger::fromBinder() non-null", client != nullptr);
    if (client == nullptr) {
        return 1;
    }

    int32_t version = -1;
    auto stVer = client->getInterfaceVersion(&version);
    checkBool("getInterfaceVersion status OK", stVer.isOk());
    checkInt("getInterfaceVersion == 12", kExpectedVersion, version);

    std::string hash;
    auto stHash = client->getInterfaceHash(&hash);
    checkBool("getInterfaceHash status OK", stHash.isOk());
    checkStrEq("getInterfaceHash == V12 hash", kExpectedHash, hash);

    printf("\n== 3. New ColorOS 17 V12 methods (txns 131..134) ==\n");
    std::string hboost;
    auto st131 = client->queryRgcpHboostInfo(&hboost);
    checkBool("txn 131 queryRgcpHboostInfo status OK", st131.isOk());
    checkBool("txn 131 has boost_ic_type=-1",
              hboost.find("boost_ic_type=-1\n") != std::string::npos);
    checkBool("txn 131 has boost_vbat=", hboost.find("boost_vbat=") != std::string::npos);
    checkBool("txn 131 has boost_cv=0", hboost.find("boost_cv=0\n") != std::string::npos);

    std::string cvRes;
    checkBool("txn 132 setCV(2499,0) -> FAIL",
              client->setCV(2499, 0, &cvRes).isOk() && cvRes == "FAIL", cvRes.c_str());
    checkBool("txn 132 setCV(5001,0) -> FAIL",
              client->setCV(5001, 0, &cvRes).isOk() && cvRes == "FAIL", cvRes.c_str());
    checkBool("txn 132 setCV(4350,0) -> FAIL (no OPlus node)",
              client->setCV(4350, 0, &cvRes).isOk() && cvRes == "FAIL", cvRes.c_str());

    std::string dsRes;
    checkBool("txn 133 getDeepSleepClustersSleepWake -> \"\"",
              client->getDeepSleepClustersSleepWake(&dsRes).isOk() && dsRes.empty());

    std::string pbRes;
    checkBool("txn 134 getPowerbankInfo(\"\", 1) -> \"-1\"",
              client->getPowerbankInfo("", 1, &pbRes).isOk() && pbRes == "-1");
    checkBool("txn 134 getPowerbankInfo(\"bogus\", 1) -> \"-1\"",
              client->getPowerbankInfo("bogus", 1, &pbRes).isOk() && pbRes == "-1");
    checkBool("txn 134 getPowerbankInfo(\"fixed\", 0) -> \"-1\"",
              client->getPowerbankInfo("fixed", 0, &pbRes).isOk() && pbRes == "-1");
    checkBool("txn 134 getPowerbankInfo(\"fixed\", 3) -> \"-1\"",
              client->getPowerbankInfo("fixed", 3, &pbRes).isOk() && pbRes == "-1");
    checkBool("txn 134 getPowerbankInfo(\"fixed\", 1) -> \"-1\" (no node)",
              client->getPowerbankInfo("fixed", 1, &pbRes).isOk() && pbRes == "-1");

    printf("\n== 4. getChgConfig flags 29/30 (19-key JSON) & flag 31 handshake ==\n");
    std::string json30;
    checkBool("getChgConfig(30) status OK", client->getChgConfig(30, "", 1, &json30).isOk());
    const char* requiredKeys[] = {
            "\"Update\":{",
            "\"notifyCode\":",
            "\"batteryRm\":",
            "\"shortCHwStatus\":",
            "\"shortIcOtpStatus\":",
            "\"otgOnline\":",
            "\"usbStatus\":",
            "\"ppsCharging\":",
            "\"ppsChargePower\":",
            "\"fastCharge\":",
            "\"enableTx\":",
            "\"wlsAdapterPower\":",
            "\"bmsStatus\":",
            "\"uiIconType\":",
            "\"uiPower\":",
            "\"cpaPower\":",
            "\"isSupportSpeedCharge\":",
            "\"bypassChgStatus\":",
            "\"chargeTimeRemaining\":",
            "\"batteryFcc\":",
    };
    bool allKeys = true;
    for (const char* key : requiredKeys) {
        if (json30.find(key) == std::string::npos) {
            printf("FAIL  missing JSON key: %s\n", key);
            allKeys = false;
            ++gFailures;
        }
    }
    checkBool("getChgConfig(30) contains all 19 keys", allKeys);
    checkBool("getChgConfig(30) chargeTimeRemaining >= 0 (never -1)",
              json30.find("\"chargeTimeRemaining\":-") == std::string::npos);
    printf("INFO  flag30 JSON: %s\n", json30.c_str());

    std::string flag31;
    checkBool("flag 31(\"30\") -> \"0\"",
              client->getChgConfig(31, "30", 1, &flag31).isOk() && flag31 == "0", flag31.c_str());
    checkBool("flag 31(\"29\") -> \"0\"",
              client->getChgConfig(31, "29", 1, &flag31).isOk() && flag31 == "0", flag31.c_str());
    checkBool("flag 31(\"24\") -> \"0\" (bypass status)",
              client->getChgConfig(31, "24", 1, &flag31).isOk() && flag31 == "0", flag31.c_str());
    checkBool("flag 31(\"46\") -> \"-1\" (no wireless PB)",
              client->getChgConfig(31, "46", 1, &flag31).isOk() && flag31 == "-1", flag31.c_str());
    checkBool("flag 31(\"999\") -> \"-1\"",
              client->getChgConfig(31, "999", 1, &flag31).isOk() && flag31 == "-1", flag31.c_str());
    checkBool("flag 31(\"\") -> \"-1\"",
              client->getChgConfig(31, "", 1, &flag31).isOk() && flag31 == "-1", flag31.c_str());
    checkBool("flag 31(\"abc\") -> \"-1\"",
              client->getChgConfig(31, "abc", 1, &flag31).isOk() && flag31 == "-1", flag31.c_str());

    printf("\n== 5. Live A52s 5G read-only sysfs telemetry ==\n");
    int32_t level = -1, vnow = -1, fcc = -1, rm = -1, cc = -1, soh = -1, cool = -1;
    int32_t icurr = -1, usbStatus = -1, acType = -1, fastChg = -1, watts = -1;
    std::string statusStr, uiSocDec, gaugeInfo;

    client->getPsyBatteryLevel(&level);
    client->getBatteryVoltageNow(&vnow);
    client->getPsyBatteryFcc(&fcc);
    client->getPsyBatteryRm(&rm);
    client->getPsyBatteryCC(&cc);
    client->getUIsohValue(&soh);
    client->getChargerCoolDown(&cool);
    client->getPsyInputCurrent(&icurr);
    client->getPsyUsbStatus(&usbStatus);
    client->getAcType(&acType);
    client->getFastCharge(&fastChg);
    client->getBattPPSChgPower(&watts);
    client->getPsyBatteryStatus(&statusStr);
    client->healthd_update_ui_soc_decimal(&uiSocDec);
    client->getBattGaugeInfo(&gaugeInfo);

    printf("INFO  level=%d%% vnow=%duV fcc=%dmAh rm=%dmAh cc=%d soh=%d%% cool=%d\n", level, vnow,
           fcc, rm, cc, soh, cool);
    printf("INFO  icurr=%dmA usbStatus=%d acType=%d fastChg=%d watts=%d status=\"%s\"\n", icurr,
           usbStatus, acType, fastChg, watts, statusStr.c_str());
    printf("INFO  ui_soc_decimal=\"%s\" gaugeInfo=\"%s\"\n", uiSocDec.c_str(), gaugeInfo.c_str());

    checkBool("live level in 1..100", level >= 1 && level <= 100);
    checkBool("live voltage_now in 3000000..4600000 uV", vnow >= 3000000 && vnow <= 4600000);
    checkBool("live fcc in 4000..5000 mAh (4500 mAh cell)", fcc >= 4000 && fcc <= 5000);
    checkBool("live rm > 0 mAh", rm > 0);
    checkBool("live cc >= 0", cc >= 0);
    checkBool("live soh in 1..100", soh >= 1 && soh <= 100);
    checkBool("live cool_down in 0..9", cool >= 0 && cool <= 9);
    checkBool("live status non-empty", !statusStr.empty());
    checkBool("live ui_soc_decimal non-empty", !uiSocDec.empty());

    printf("\n== 6. Strict input sanitization (non-mutating edge cases) ==\n");
    int32_t ret = 0;
    checkBool("setChargerCoolDown(\"abc\") -> -1",
              client->setChargerCoolDown("abc", &ret).isOk() && ret == -1);
    checkBool("setChargerCoolDown(\"-1\") -> -1",
              client->setChargerCoolDown("-1", &ret).isOk() && ret == -1);
    checkBool("setChargerCoolDown(\"\") -> -1",
              client->setChargerCoolDown("", &ret).isOk() && ret == -1);
    checkBool("setPsyOtgSwitch(\"2\") -> -1",
              client->setPsyOtgSwitch("2", &ret).isOk() && ret == -1);
    checkBool("setPsyOtgSwitch(\"abc\") -> -1",
              client->setPsyOtgSwitch("abc", &ret).isOk() && ret == -1);

    printf("\n== 7. Regression tests (cool_down monotonicity, uevent, clean sentinels) ==\n");
    {
        int32_t orient = -1;
        std::string sn;
        checkBool("getPsyTypeOrientation == 0 (no ccic/state cross-wire)",
                  client->getPsyTypeOrientation(&orient).isOk() && orient == 0);
        checkBool("getPsyBatterySN == \"\" (no batt_battery_id cross-wire)",
                  client->getPsyBatterySN(&sn).isOk() && sn.empty());

        int ufd = socket(PF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK,
                         NETLINK_KOBJECT_UEVENT);
        checkBool("NETLINK_KOBJECT_UEVENT socket >= 0", ufd >= 0);
        if (ufd >= 0) {
            close(ufd);
        }

        // Regression: refreshIfStale() must NOT serve stale cached data when
        // Samsung node fixture overrides (hv_charger_status / direct_charging_status)
        // change within 250ms.
        {
            const char* tmpHv = "/data/local/tmp/v12_hv_test";
            const char* tmpDc = "/data/local/tmp/v12_dc_test";
            const char* tmpType = "/data/local/tmp/v12_type_test";
            {
                std::ofstream f1(tmpHv); f1 << "0";
                std::ofstream f2(tmpDc); f2 << "0";
                std::ofstream f3(tmpType); f3 << "USB";
            }
            setenv("OPLUS_CHARGER_HV_STATUS_NODE", tmpHv, 1);
            setenv("OPLUS_CHARGER_DC_STATUS_NODE", tmpDc, 1);
            setenv("OPLUS_CHARGER_CHG_TYPE_NODE", tmpType, 1);

            auto fcImpl = ndk::SharedRefBase::make<Charger>();
            auto fcClient = ICharger::fromBinder(fcImpl->asBinder());
            int32_t w0 = -1, w1 = -1, w2 = -1;
            fcClient->getBattPPSChgPower(&w0);
            { std::ofstream f(tmpHv, std::ios::trunc); f << "1"; }
            fcClient->getBattPPSChgPower(&w1);
            { std::ofstream f(tmpDc, std::ios::trunc); f << "1"; }
            fcClient->getBattPPSChgPower(&w2);
            // If device is currently online (USB/AC), fixture transitions must be
            // observed immediately (0 -> 15 -> 25) even within <250ms.
            if (statusStr != "Discharging" && statusStr != "Not charging") {
                char fbuf[96];
                snprintf(fbuf, sizeof(fbuf), "watts=%d->%d->%d", w0, w1, w2);
                checkBool("refreshIfStale respects Samsung fixture overrides immediately",
                          w0 == 0 && w1 == 15 && w2 == 25, fbuf);
            }
            unsetenv("OPLUS_CHARGER_HV_STATUS_NODE");
            unsetenv("OPLUS_CHARGER_DC_STATUS_NODE");
            unsetenv("OPLUS_CHARGER_CHG_TYPE_NODE");
            unlink(tmpHv);
            unlink(tmpDc);
            unlink(tmpType);
        }

        const char* tmpSiop = "/data/local/tmp/v12_siop_test";
        {
            std::ofstream f(tmpSiop);
            f << "100";
        }
        setenv("OPLUS_CHARGER_SIOP_NODE", tmpSiop, 1);
        struct CoolCase {
            const char* in;
            const char* want;
        };
        const CoolCase coolCases[] = {
                {"0", "100"}, {"1", "90"}, {"5", "50"}, {"9", "10"},
                {"10", "10"}, {"15", "10"}, {"32", "10"}, {"100", "10"},
        };
        for (const CoolCase& cc : coolCases) {
            // Regular temp files do not auto-truncate on O_WRONLY like sysfs nodes do.
            { std::ofstream trunc(tmpSiop, std::ios::trunc); }
            int32_t wrc = -1;
            client->setChargerCoolDown(cc.in, &wrc);
            std::ifstream in(tmpSiop);
            std::string got;
            in >> got;
            std::string label = std::string("setChargerCoolDown(") + cc.in + ") -> siop " + cc.want;
            checkStrEq(label.c_str(), cc.want, got);
        }
        unsetenv("OPLUS_CHARGER_SIOP_NODE");
        unlink(tmpSiop);

        // Prove monitor loop dynamically enforces 80% charge limit AND 15% safety floor
        // as battery capacity changes without clobbering on startup.
        const char* tmpCap = "/data/local/tmp/v12_cap_test";
        const char* tmpBypass = "/data/local/tmp/v12_bypass_test";
        const char* tmpPt = "/data/local/tmp/v12_pt_test";
        {
            std::ofstream f1(tmpCap); f1 << "79";
            std::ofstream f2(tmpBypass); f2 << "0";
            std::ofstream f3(tmpPt); f3 << "0";
        }
        setenv("OPLUS_CHARGER_CAPACITY_PATH", tmpCap, 1);
        setenv("OPLUS_CHARGER_BYPASS_NODE", tmpBypass, 1);
        setenv("OPLUS_CHARGER_PASSTHROUGH_NODE", tmpPt, 1);

        auto readFileInt = [](const char* p) -> int {
            std::ifstream f(p);
            int v = -1;
            f >> v;
            return v;
        };
        auto waitForBypass = [&](int want, int maxMs) -> bool {
            for (int waited = 0; waited <= maxMs; waited += 100) {
                if (readFileInt(tmpBypass) == want) return true;
                usleep(100 * 1000);
            }
            return readFileInt(tmpBypass) == want;
        };

        // Start monitor loop on a dedicated scoped Charger so ~Charger() joins
        // the monitor thread before we unset the fixture env vars.
        {
            auto monImpl = ndk::SharedRefBase::make<Charger>();
            auto monClient = ICharger::fromBinder(monImpl->asBinder());
            monImpl->start();
            int32_t cfgRc = -1;
            monClient->setChgConfig(14, "2++1+80", 1, &cfgRc);
            checkBool("80% limit at 79% -> bypass node stays 0", readFileInt(tmpBypass) == 0);
            { std::ofstream f(tmpCap); f << "80"; }
            checkBool("80% limit crossed (79->80%) -> monitor flips bypass to 1",
                      waitForBypass(1, 2500));
            { std::ofstream f(tmpCap); f << "79"; }
            checkBool("80% limit dropped (80->79%) -> monitor flips bypass to 0",
                      waitForBypass(0, 2500));

            // Disable 80% limit; enable GameSpace bypass at 20% -> 1, then drop to 14% -> safety floor 0.
            monClient->setChgConfig(14, "2++0+80", 1, &cfgRc);
            { std::ofstream f(tmpCap); f << "20"; }
            monClient->setChgConfig(25, "1+switch=1", 1, &cfgRc);
            checkBool("GameSpace bypass at 20% -> bypass node == 1", readFileInt(tmpBypass) == 1);
            { std::ofstream f(tmpCap); f << "14"; }
            checkBool("GameSpace bypass dropped below 15% floor (20->14%) -> monitor flips to 0",
                      waitForBypass(0, 2500));
            monClient->setChgConfig(25, "1+switch=0", 1, &cfgRc);

            // Regression: turning GameSpace bypass OFF while 80% charge limit
            // keeps batt_slate_mode==1 must still clear stale pass_through==1.
            { std::ofstream f(tmpCap); f << "85"; }
            { std::ofstream f(tmpPt); f << "1"; }
            monClient->setChgConfig(14, "2++1+80", 1, &cfgRc);
            monClient->setChgConfig(25, "1+switch=0", 1, &cfgRc);
            checkBool("80% limit active + game bypass off -> bypass==1 & pass_through==0",
                      readFileInt(tmpBypass) == 1 && readFileInt(tmpPt) == 0);
            monClient->setChgConfig(14, "2++0+80", 1, &cfgRc);
        }

        unsetenv("OPLUS_CHARGER_CAPACITY_PATH");
        unsetenv("OPLUS_CHARGER_BYPASS_NODE");
        unsetenv("OPLUS_CHARGER_PASSTHROUGH_NODE");
        unlink(tmpCap);
        unlink(tmpBypass);
        unlink(tmpPt);
    }

    printf("\n%s: %d failure(s)\n", gFailures == 0 ? "PASS" : "FAIL", gFailures);
    return gFailures == 0 ? 0 : 1;
}
