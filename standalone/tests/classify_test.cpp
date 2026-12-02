// classify_test.cpp - host/device proof of Samsung Galaxy A52s 5G (SM7325)
// 15 W Fast Charging / 25 W Super Fast Charging classification.
//
// Drives the real FastChargeDetector against fixture files so every result is
// produced by the shipped HAL logic.
//
// Expected classification on A52s 5G (SM5714 + PCA9468 25 W PPS):
//   < 15 W   -> UNKNOWN (0)  normal
//   15..24 W -> VOOC    (1)  fast charge (15 W AFC / QC / PD)
//   >= 25 W  -> SVOOC   (2)  Super Fast Charging (25 W PPS direct charge)
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>

#include "charger/FastChargeDetector.h"

namespace {

using vendor::oplus::hardware::charger::FastChargeDetector;
using vendor::oplus::hardware::charger::FastChargeNodes;
using vendor::oplus::hardware::charger::FastChargeState;

int g_failures = 0;

void writeFile(const std::string& path, const std::string& content) {
    std::ofstream out(path);
    out << content;
}

std::string fixture(const std::string& dir, const char* name) {
    return dir + "/" + name;
}

FastChargeState runOplusOrWattsCase(const std::string& dir, const std::string& tech, int fast,
                                    const std::string& pump, const std::string& cap) {
    const std::string techPath = fixture(dir, "tech");
    const std::string fastPath = fixture(dir, "fast");
    const std::string pumpPath = fixture(dir, "pump");
    const std::string capPath = fixture(dir, "cap");

    writeFile(techPath, tech);
    writeFile(fastPath, std::to_string(fast));
    writeFile(pumpPath, pump);
    writeFile(capPath, cap);

    FastChargeNodes nodes;
    nodes.oplusChargeTechnology = techPath.c_str();
    nodes.oplusFastCharge = fastPath.c_str();
    nodes.pumpExpress = pumpPath.c_str();
    nodes.adapterCapacity = capPath.c_str();

    FastChargeDetector detector(nodes);
    return detector.state();
}

FastChargeState runSamsungCase(const std::string& dir, int acOnline, int usbOnline,
                               const std::string& status, int hvStatus, int dcStatus,
                               const std::string& chargingType, int dcVbusMv, int dcIinMa) {
    const std::string acPath = fixture(dir, "ac_online");
    const std::string usbPath = fixture(dir, "usb_online");
    const std::string wlPath = fixture(dir, "wl_online");
    const std::string statusPath = fixture(dir, "status");
    const std::string hvPath = fixture(dir, "hv_charger_status");
    const std::string dcPath = fixture(dir, "direct_charging_status");
    const std::string typePath = fixture(dir, "charging_type");
    const std::string vbusPath = fixture(dir, "dc_vbus");
    const std::string iinPath = fixture(dir, "direct_charging_iin");

    writeFile(acPath, std::to_string(acOnline));
    writeFile(usbPath, std::to_string(usbOnline));
    writeFile(wlPath, "0");
    writeFile(statusPath, status);
    writeFile(hvPath, std::to_string(hvStatus));
    writeFile(dcPath, std::to_string(dcStatus));
    writeFile(typePath, chargingType);
    writeFile(vbusPath, std::to_string(dcVbusMv));
    writeFile(iinPath, std::to_string(dcIinMa));

    FastChargeNodes nodes;
    nodes.acOnline = acPath.c_str();
    nodes.usbOnline = usbPath.c_str();
    nodes.wirelessOnline = wlPath.c_str();
    nodes.batteryStatus = statusPath.c_str();
    nodes.hvChargerStatus = hvPath.c_str();
    nodes.directChargingStatus = dcPath.c_str();
    nodes.chargingType = typePath.c_str();
    nodes.dcVbus = vbusPath.c_str();
    nodes.directChargingIin = iinPath.c_str();

    FastChargeDetector detector(nodes);
    return detector.state();
}

void expectState(const char* label, const FastChargeState& state, int wantType, int wantFast,
                 int wantMinWatts, const char* wantName) {
    bool ok = (state.fastChgType == wantType) && (state.fastCharge == wantFast) &&
              (state.watts >= wantMinWatts);
    printf("%s  %-34s type=%d (%s)  fast=%d  watts=%d  pump=%d  valid=%d\n",
           ok ? "OK  " : "FAIL", label, state.fastChgType,
           FastChargeDetector::technologyName(state.fastChgType), state.fastCharge, state.watts,
           state.pumpEngaged ? 1 : 0, state.valid ? 1 : 0);
    if (!ok) {
        printf("      expected type=%d (%s) fast=%d watts>=%d\n", wantType, wantName, wantFast,
               wantMinWatts);
        ++g_failures;
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) {
        printf("usage: %s <fixture-dir>\n", argv[0]);
        return 2;
    }
    const std::string dir = argv[1];

    printf("== classifyWatts threshold table (A52s 15 W / 25 W) ==\n");
    struct Case {
        int watts;
        int want;
        const char* name;
    };
    const Case cases[] = {
            {0, 0, "UNKNOWN"},  {5, 0, "UNKNOWN"},  {10, 0, "UNKNOWN"}, {14, 0, "UNKNOWN"},
            {15, 1, "VOOC"},    {18, 1, "VOOC"},    {24, 1, "VOOC"},    {25, 2, "SVOOC"},
            {45, 2, "SVOOC"},   {65, 2, "SVOOC"},
    };
    for (const Case& c : cases) {
        int got = FastChargeDetector::classifyWatts(c.watts);
        bool ok = (got == c.want);
        printf("%s  %3d W -> type=%d (%-7s) expected %d (%s)\n", ok ? "OK  " : "FAIL", c.watts, got,
               FastChargeDetector::technologyName(got), c.want, c.name);
        if (!ok) {
            ++g_failures;
        }
    }

    printf("\n== fixture watts classification ==\n");
    expectState("normal 5 W", runOplusOrWattsCase(dir, "", 0, "0", "5"), 0, 0, 0, "UNKNOWN");
    expectState("fast charge 15 W", runOplusOrWattsCase(dir, "", 0, "1", "15"), 1, 1, 15, "VOOC");
    expectState("fast charge 18 W", runOplusOrWattsCase(dir, "", 0, "1", "18"), 1, 1, 18, "VOOC");
    expectState("super fast 25 W", runOplusOrWattsCase(dir, "", 0, "1", "25"), 2, 1, 25, "SVOOC");

    printf("\n== oplus driver present: kernel verdict wins ==\n");
    expectState("oplus says VOOC", runOplusOrWattsCase(dir, "VOOC\n", 1, "0", "0"), 1, 1, 0, "VOOC");
    expectState("oplus says SVOOC", runOplusOrWattsCase(dir, "SVOOC\n", 1, "0", "0"), 2, 1, 0,
                "SVOOC");
    expectState("oplus says PD", runOplusOrWattsCase(dir, "PD\n", 0, "0", "0"), 3, 0, 0, "PD");

    printf("\n== Samsung A52s SM5714 + PCA9468 live-node classification ==\n");
    expectState("discharging (unplugged)",
                runSamsungCase(dir, 0, 0, "Discharging", 0, 0, "NONE", 0, 0), 0, 0, 0, "UNKNOWN");
    expectState("USB 5 W charging", runSamsungCase(dir, 0, 1, "Charging", 0, 0, "USB", 0, 0), 0, 0,
                0, "UNKNOWN");
    expectState("AFC 15 W (hv_charger_status=1)",
                runSamsungCase(dir, 1, 0, "Charging", 1, 0, "AFC", 0, 0), 1, 1, 15, "VOOC");
    expectState("PD 15 W (charging_type=PD)",
                runSamsungCase(dir, 1, 0, "Charging", 0, 0, "PDIC", 0, 0), 1, 1, 15, "VOOC");
    expectState("PPS 25 W (direct_charging_status=1)",
                runSamsungCase(dir, 1, 0, "Charging", 2, 1, "PDIC_APDO", 9200, 2700), 2, 1, 25,
                "SVOOC");
    expectState("HV_ERR fallback (not fast charge)",
                runSamsungCase(dir, 1, 0, "Charging", 0, 0, "HV_ERR", 0, 0), 0, 0, 0, "UNKNOWN");
    expectState("PPS 25 W (hv_charger_status=2)",
                runSamsungCase(dir, 1, 0, "Charging", 2, 0, "HV_TA", 0, 0), 2, 1, 25, "SVOOC");

    printf("\n%s: %d failure(s)\n", g_failures == 0 ? "PASS" : "FAIL", g_failures);
    return g_failures == 0 ? 0 : 1;
}
