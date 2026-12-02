// service.cpp - ColorOS 17 V12 ICharger HAL entry point for Samsung A52s 5G.
//
// Self-contained LL-NDK platform binder declarations avoid requiring an
// external AOSP source tree while linking strictly against LL-NDK
// libbinder_ndk.so. VINTF stability is marked by BnCharger::createBinder()
// via -DBINDER_STABILITY_SUPPORT -> AIBinder_markVintfStability.
#include <android/binder_ibinder.h>
#include <android/binder_status.h>
#include <android/log.h>

#include <cstdint>
#include <cstdlib>
#include <memory>
#include <string>

#include "aidl/vendor/oplus/hardware/charger/BnCharger.h"
#include "aidl/vendor/oplus/hardware/charger/ICharger.h"
#include "charger/Charger.h"
#include "debug_log.h"

extern "C" {
binder_status_t AServiceManager_addService(AIBinder* binder, const char* instance);
bool ABinderProcess_setThreadPoolMaxThreadCount(uint32_t numThreads);
void ABinderProcess_startThreadPool(void);
void ABinderProcess_joinThreadPool(void);
}

namespace vendor {
namespace oplus {
namespace hardware {
namespace charger {
namespace {

const char kServiceName[] = "vendor.oplus.hardware.charger.ICharger";
const char kDefaultServiceName[] = "vendor.oplus.hardware.charger.ICharger/default";
const char kLogTag[] = "vendor.oplus.hardware.charger-V12-service";

std::string resolveServiceName() {
    const char* override = std::getenv("OPLUS_CHARGER_INSTANCE");
    if (override != nullptr && override[0] != '\0') {
        return std::string(kServiceName) + "/" + override;
    }
    return std::string(kDefaultServiceName);
}

}  // namespace

int registerChargerService() {
    std::shared_ptr<::aidl::vendor::oplus::hardware::charger::ICharger> service =
            ndk::SharedRefBase::make<vendor::oplus::hardware::charger::Charger>();

    const std::string name = resolveServiceName();
    ::ndk::SpAIBinder binder = service->asBinder();
    binder_status_t status = AServiceManager_addService(binder.get(), name.c_str());
    if (status != STATUS_OK) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag,
                            "addService(%s) failed: %d", name.c_str(), status);
        return -1;
    }

    auto* charger = static_cast<vendor::oplus::hardware::charger::Charger*>(service.get());
    if (charger != nullptr) {
        charger->start();
    }
    if (rianixia_debug::debug_enabled()) {
        __android_log_print(ANDROID_LOG_INFO, kLogTag, "registerChargerService%d", 0);
    }
    return 0;
}

}  // namespace charger
}  // namespace hardware
}  // namespace oplus
}  // namespace vendor

int main(int /*argc*/, char** /*argv*/) {
    using namespace vendor::oplus::hardware::charger;

    if (!ABinderProcess_setThreadPoolMaxThreadCount(4)) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag,
                            "ABinderProcess_setThreadPoolMaxThreadCount(4) failed");
    }
    ABinderProcess_startThreadPool();

    int status = registerChargerService();
    if (status != 0) {
        __android_log_print(ANDROID_LOG_ERROR, kLogTag,
                            "registerChargerService%d", status);
        return 1;
    }
    if (rianixia_debug::debug_enabled()) {
        __android_log_print(ANDROID_LOG_INFO, kLogTag,
                            "oplus charger V12 service start");
    }

    ABinderProcess_joinThreadPool();
    return 0;
}
