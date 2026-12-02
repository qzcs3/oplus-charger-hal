// testKitFeatureTestResult.aidl - AIDL parcelable for charger test-kit results.
//
// Wire field order verified by disassembling ColorOS 17
// vendor.oplus.hardware.charger-V12-ndk.so (writeToParcel/readFromParcel)
// and vendor.oplus.hardware.charger-V12-java.jar:
//   field 0: String str (AParcel_writeString)
//   field 1: int ret    (AParcel_writeInt32)
package vendor.oplus.hardware.charger;

@VintfStability
parcelable testKitFeatureTestResult {
    String str;
    int ret;
}
