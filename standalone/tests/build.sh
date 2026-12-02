#!/usr/bin/env bash
# Build host and device-side test binaries for ColorOS 17 ICharger V12 (A52s 5G).
#
# Host binaries:
#   bypass_policy_test_host - BypassPolicy unit tests
#   classify_test_host      - FastChargeDetector A52s 15W/25W fixture tests
#
# Device binaries (ARM64 Android):
#   v12_local_probe - in-process V12 AIDL + AParcel + live A52s sysfs probe
#   probe           - remote AIDL client probe against running service
#   raw_hash        - reserved VINTF version/hash binder transaction probe
#   feature_probe   - live feature getter probe
#   classify_test   - device-side FastChargeDetector fixture test
#   node_probe      - sysfs node readability probe
#
# Usage:  ./standalone/tests/build.sh
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/../.." && pwd)"
ROM_TREE="${ROM_TREE:-$ROOT/../../../target}"
BUILD="$ROOT/standalone/build"
DIST="$ROOT/standalone/dist"
API="${API:-34}"

# Reuse the toolchain discovery of the main build.
# shellcheck disable=SC1091
source <(sed -n '/^find_ndk()/,/^}/p;/^find_aidl()/,/^}/p;/^find_libbinder_ndk()/,/^}/p' "$ROOT/standalone/build.sh")

TOOLCHAIN="$(find_ndk)" || { echo "ERROR: no NDK found"; exit 1; }
AIDL_BIN="$(find_aidl)" || { echo "ERROR: no aidl found"; exit 1; }
BINDER_LIB="$(find_libbinder_ndk)" || { echo "ERROR: no usable LL-NDK libbinder_ndk.so found"; exit 1; }
CXX="$TOOLCHAIN/bin/aarch64-linux-android${API}-clang++"
HOST_CXX="${HOST_CXX:-c++}"
SYSROOT="$TOOLCHAIN/sysroot"
COMPAT_INC="$ROOT/src/compat_include"

GEN="$BUILD/aidl_gen"
if [ ! -f "$GEN/aidl/vendor/oplus/hardware/charger/ICharger.h" ]; then
    echo "ERROR: no generated AIDL stubs in $GEN - run standalone/build.sh first"
    exit 1
fi

mkdir -p "$DIST/tests" "$BUILD/obj"

COMMON_ARM64_FLAGS=(
    --target=aarch64-linux-android${API}
    -std=c++20
    -fno-exceptions
    -fno-rtti
    -Wall
    -Werror
    -O2
    -DBINDER_STABILITY_SUPPORT
    -I"$COMPAT_INC"
    -I"$GEN"
    -I"$ROOT/include"
    -I"$ROOT/src"
    --sysroot="$SYSROOT"
)

echo "== compiling host unit tests =="
"$HOST_CXX" \
    -std=c++20 \
    -Wall \
    -Werror \
    -O2 \
    -I"$ROOT/include" \
    "$HERE/bypass_policy_test.cpp" \
    "$ROOT/src/BypassPolicy.cpp" \
    -o "$DIST/tests/bypass_policy_test_host"

"$HOST_CXX" \
    -std=c++20 \
    -Wall \
    -Werror \
    -O2 \
    -I"$ROOT/include" \
    "$HERE/classify_test.cpp" \
    "$ROOT/src/FastChargeDetector.cpp" \
    -o "$DIST/tests/classify_test_host"

echo "== compiling v12_local_probe (ARM64 in-process V12 + live A52s probe) =="
"$CXX" \
    "${COMMON_ARM64_FLAGS[@]}" \
    "$HERE/v12_local_probe.cpp" \
    "$ROOT/src/Charger.cpp" \
    "$ROOT/src/ChargerManual.cpp" \
    "$ROOT/src/ChgDetectionCheck.cpp" \
    "$ROOT/src/NodeControl.cpp" \
    "$ROOT/src/FastChargeDetector.cpp" \
    "$ROOT/src/BypassPolicy.cpp" \
    "$GEN/vendor/oplus/hardware/charger/ICharger.cpp" \
    "$GEN/vendor/oplus/hardware/charger/testKitFeatureTestResult.cpp" \
    -static-libstdc++ \
    -llog \
    "$BINDER_LIB" \
    -o "$DIST/tests/v12_local_probe"

echo "== compiling probe =="
"$CXX" \
    "${COMMON_ARM64_FLAGS[@]}" \
    "$HERE/probe.cpp" \
    "$GEN/vendor/oplus/hardware/charger/ICharger.cpp" \
    "$GEN/vendor/oplus/hardware/charger/testKitFeatureTestResult.cpp" \
    -static-libstdc++ \
    -llog \
    "$BINDER_LIB" \
    -o "$DIST/tests/probe"

echo "== compiling classify_test (ARM64) =="
"$CXX" \
    "${COMMON_ARM64_FLAGS[@]}" \
    "$HERE/classify_test.cpp" \
    "$ROOT/src/FastChargeDetector.cpp" \
    -static-libstdc++ \
    -o "$DIST/tests/classify_test"

echo "== compiling raw_hash =="
"$CXX" \
    "${COMMON_ARM64_FLAGS[@]}" \
    "$HERE/raw_hash.cpp" \
    "$GEN/vendor/oplus/hardware/charger/ICharger.cpp" \
    "$GEN/vendor/oplus/hardware/charger/testKitFeatureTestResult.cpp" \
    -static-libstdc++ \
    -llog \
    "$BINDER_LIB" \
    -o "$DIST/tests/raw_hash"

echo "== compiling feature_probe =="
"$CXX" \
    "${COMMON_ARM64_FLAGS[@]}" \
    "$HERE/feature_probe.cpp" \
    "$GEN/vendor/oplus/hardware/charger/ICharger.cpp" \
    "$GEN/vendor/oplus/hardware/charger/testKitFeatureTestResult.cpp" \
    -static-libstdc++ \
    -llog \
    "$BINDER_LIB" \
    -o "$DIST/tests/feature_probe"

echo "== compiling node_probe =="
"$CXX" \
    --target=aarch64-linux-android${API} \
    -std=c++20 \
    -fno-exceptions \
    -fno-rtti \
    -Wall \
    -Werror \
    -O2 \
    --sysroot="$SYSROOT" \
    "$HERE/node_probe.cpp" \
    -static-libstdc++ \
    -o "$DIST/tests/node_probe"

echo "== built =="
ls -l "$DIST/tests/"
