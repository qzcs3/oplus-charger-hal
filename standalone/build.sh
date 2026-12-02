#!/usr/bin/env bash
# Standalone host build of ColorOS 17 V12 OPlus Charger HAL for Samsung Galaxy
# A52s 5G (SM7325 / aarch64-linux-android) using Android NDK 27 + SDK aidl 34.
#
# Never modifies target/ or flashes the device.
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd "$HERE/.." && pwd)"
ROM_TREE="${ROM_TREE:-$ROOT/../../../target}"
BUILD="$ROOT/standalone/build"
DIST="$ROOT/standalone/dist"
API="${API:-30}"

V12_VERSION="12"
V12_HASH="868f0bbef40e886a9d0f2c16520c828858cc2980"

find_ndk() {
    local candidates=()
    [ -n "${NDK:-}" ] && candidates+=("$NDK")
    [ -n "${ANDROID_NDK_ROOT:-}" ] && candidates+=("$ANDROID_NDK_ROOT")
    [ -n "${ANDROID_NDK_HOME:-}" ] && candidates+=("$ANDROID_NDK_HOME")
    candidates+=(
        /home/spize/dev/Android/Sdk/ndk/27.0.12077973
        /home/spize/dev/Android/Sdk/ndk/28.2.13676358
        /opt/android-sdk/ndk/27.3.13750724
    )
    for c in "${candidates[@]}"; do
        [ -d "$c" ] || continue
        if [ -x "$c/toolchains/llvm/prebuilt/linux-x86_64/bin/clang++" ]; then
            echo "$c/toolchains/llvm/prebuilt/linux-x86_64"
            return 0
        fi
        if [ -x "$c/bin/clang++" ]; then
            echo "$c"
            return 0
        fi
    done
    return 1
}

find_aidl() {
    local candidates=()
    [ -n "${AIDL:-}" ] && candidates+=("$AIDL")
    candidates+=(
        /home/spize/dev/Android/Sdk/build-tools/34.0.0/aidl
        /home/spize/dev/Android/Sdk/build-tools/35.0.0/aidl
        /opt/android-sdk/build-tools/34.0.0/aidl
    )
    for c in "${candidates[@]}"; do
        [ -x "$c" ] && { echo "$c"; return 0; }
    done
    return 1
}

find_libbinder_ndk() {
    local candidates=()
    [ -n "${LIBBINDER_NDK:-}" ] && candidates+=("$LIBBINDER_NDK")
    [ -n "${BINDER_LIB:-}" ] && candidates+=("$BINDER_LIB")
    candidates+=(
        "$ROM_TREE/system/system/lib64/libbinder_ndk.so"
        "$ROM_TREE/vendor/lib64/libbinder_ndk.so"
    )
    for c in "${candidates[@]}"; do
        if [ -f "$c" ]; then
            if llvm-nm -D --defined-only "$c" 2>/dev/null |
                    grep -q 'AServiceManager_addService'; then
                echo "$c"
                return 0
            fi
        fi
    done
    return 1
}

TOOLCHAIN="$(find_ndk)" || { echo "ERROR: no NDK found (set NDK=/path/to/ndk)"; exit 1; }
AIDL_BIN="$(find_aidl)" || { echo "ERROR: no SDK aidl found (set AIDL=/path/to/aidl)"; exit 1; }
BINDER_LIB="$(find_libbinder_ndk)" || {
    echo "ERROR: no usable LL-NDK libbinder_ndk.so found (set LIBBINDER_NDK)"; exit 1; }
CXX="$TOOLCHAIN/bin/aarch64-linux-android${API}-clang++"
LLVM_STRIP="$TOOLCHAIN/bin/llvm-strip"
[ -x "$CXX" ] || { echo "ERROR: $CXX is missing"; exit 1; }
[ -x "$LLVM_STRIP" ] || { echo "ERROR: $LLVM_STRIP is missing"; exit 1; }
SYSROOT="$TOOLCHAIN/sysroot"

echo "toolchain : $TOOLCHAIN"
echo "aidl      : $AIDL_BIN"
echo "binder lib: $BINDER_LIB"
echo "api       : $API"
echo "interface : V${V12_VERSION} (${V12_HASH})"

rm -rf "$BUILD"
mkdir -p "$BUILD/obj" "$DIST/vendor/bin/hw"

# 1. Generate ColorOS 17 V12 AIDL NDK stubs (@VintfStability)
echo "== generating AIDL V${V12_VERSION} stubs =="
GEN="$BUILD/aidl_gen"
mkdir -p "$GEN"
for f in "$ROOT"/aidl/vendor/oplus/hardware/charger/*.aidl; do
    "$AIDL_BIN" \
        --lang=ndk \
        --structured \
        --stability=vintf \
        --version="$V12_VERSION" \
        --hash="$V12_HASH" \
        -I "$ROOT/aidl" \
        --header_out="$GEN" \
        -o "$GEN" \
        "$f"
done
if [ ! -f "$GEN/aidl/vendor/oplus/hardware/charger/ICharger.h" ]; then
    echo "ERROR: aidl did not produce ICharger.h"
    exit 1
fi

# 2. Compile with VINTF stability support & dead-code section GC
echo "== compiling =="
COMMON_FLAGS=(
    --target=aarch64-linux-android${API}
    -std=c++20
    -fno-exceptions
    -fno-rtti
    -fPIC
    -fvisibility=hidden
    -ffunction-sections
    -fdata-sections
    -DBINDER_STABILITY_SUPPORT
    -O2
    -I"$ROOT/include"
    -I"$ROOT/src/compat_include"
    -I"$GEN"
    --sysroot="$SYSROOT"
)
STRICT_FLAGS=(-Wall -Wextra -Werror -Wno-unused-parameter -Wno-deprecated-declarations)

OWN_SOURCES=(
    "$ROOT/src/BypassPolicy.cpp"
    "$ROOT/src/Charger.cpp"
    "$ROOT/src/ChargerManual.cpp"
    "$ROOT/src/ChgDetectionCheck.cpp"
    "$ROOT/src/FastChargeDetector.cpp"
    "$ROOT/src/NodeControl.cpp"
    "$ROOT/src/service.cpp"
)
GEN_SOURCES=()
while IFS= read -r gen; do
    GEN_SOURCES+=("$gen")
done < <(find "$GEN/vendor" -name '*.cpp' | sort)

OBJECTS=()
for src in "${OWN_SOURCES[@]}"; do
    obj="$BUILD/obj/$(echo "${src#$ROOT/}" | tr '/' '_').o"
    "$CXX" "${COMMON_FLAGS[@]}" "${STRICT_FLAGS[@]}" -c "$src" -o "$obj"
    OBJECTS+=("$obj")
done
for src in "${GEN_SOURCES[@]}"; do
    obj="$BUILD/obj/$(echo "${src#$ROOT/}" | tr '/' '_').o"
    "$CXX" "${COMMON_FLAGS[@]}" -Wno-deprecated-declarations -c "$src" -o "$obj"
    OBJECTS+=("$obj")
done

# 3. Link strictly against LL-NDK (libbinder_ndk + liblog + static libc++)
echo "== linking =="
SYSROOT_LIB="$SYSROOT/usr/lib/aarch64-linux-android"
[ -f "$SYSROOT_LIB/libc++_static.a" ] || { echo "ERROR: libc++_static.a missing"; exit 1; }

OUT="$DIST/vendor/bin/hw/vendor.oplus.hardware.charger-V12-service"
BINDER_DIR="$(dirname "$BINDER_LIB")"
"$CXX" \
    --target=aarch64-linux-android${API} \
    -fno-exceptions \
    -fno-rtti \
    -fPIC -pie \
    --sysroot="$SYSROOT" \
    -Wl,-z,relro,-z,now \
    -Wl,--gc-sections \
    -Wl,--as-needed \
    -Wl,--no-undefined \
    "${OBJECTS[@]}" \
    "$SYSROOT_LIB/libc++_static.a" \
    "$SYSROOT_LIB/libc++abi.a" \
    -L"$BINDER_DIR" -Wl,--no-as-needed -lbinder_ndk -llog -Wl,--as-needed \
    -o "$OUT"

"$LLVM_STRIP" --strip-unneeded "$OUT"
echo "== built =="
ls -l "$OUT"

"$HERE/verify.sh" "$OUT"
