#!/usr/bin/env bash
# Offline verification of the ColorOS 17 V12 A52s SM7325 OPlus Charger HAL.
set -uo pipefail

HERE_VERIFY="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
WORK="$HERE_VERIFY/build/verify_work"
mkdir -p "$WORK"
trap 'rm -rf "$WORK"' EXIT

BIN="${1:-$HERE_VERIFY/dist/vendor/bin/hw/vendor.oplus.hardware.charger-V12-service}"
[ -f "$BIN" ] || { echo "FAIL: $BIN does not exist"; exit 1; }

fail=0
check() {
    local name="$1"; shift
    if "$@" >/dev/null 2>&1; then
        echo "PASS  $name"
    else
        echo "FAIL  $name"
        fail=1
    fi
}

echo "== artifact =="
file "$BIN"

check "ELF64 AArch64 PIE" bash -c "file '$BIN' | grep -q 'ELF 64-bit LSB pie executable, ARM aarch64'"
check "Android linker64" bash -c "file '$BIN' | grep -q '/system/bin/linker64'"

echo
echo "== dynamic dependencies (strict LL-NDK) =="
NEEDED="$(llvm-readelf -d "$BIN" 2>/dev/null | grep NEEDED | sed 's/.*\[\(.*\)\]/\1/')"
echo "$NEEDED" | sed 's/^/  /'
for lib in $NEEDED; do
    case "$lib" in
        libc.so|libdl.so|libm.so|liblog.so|libbinder_ndk.so)
            echo "PASS  $lib is LL-NDK / bionic core" ;;
        *)
            echo "FAIL  $lib is NOT allowed in vendor LL-NDK binary"
            fail=1 ;;
    esac
done

echo
echo "== VINTF stability import =="
llvm-nm -D --undefined-only "$BIN" > "$WORK/undef.txt" 2>/dev/null
if grep -q 'AIBinder_markVintfStability' "$WORK/undef.txt"; then
    echo "PASS  AIBinder_markVintfStability imported"
else
    echo "FAIL  AIBinder_markVintfStability NOT imported (VINTF stability broken!)"
    fail=1
fi

echo
echo "== interface identity (ColorOS 17 V12) =="
llvm-strings -n 6 "$BIN" > "$WORK/strings.txt"
if grep -qx 'vendor.oplus.hardware.charger.ICharger' "$WORK/strings.txt"; then
    echo "PASS  AIDL descriptor matches vendor.oplus.hardware.charger.ICharger"
else
    echo "FAIL  AIDL descriptor missing"
    fail=1
fi
if grep -qx '868f0bbef40e886a9d0f2c16520c828858cc2980' "$WORK/strings.txt"; then
    echo "PASS  ColorOS 17 V12 interface hash present"
else
    echo "FAIL  ColorOS 17 V12 interface hash missing"
    fail=1
fi
if grep -qx 'vendor.oplus.hardware.charger.ICharger/default' "$WORK/strings.txt"; then
    echo "PASS  service instance vendor.oplus.hardware.charger.ICharger/default present"
else
    echo "FAIL  service instance missing"
    fail=1
fi

echo
echo "== verified A52s SM7325 sysfs nodes =="
for path in /sys/class/power_supply/battery/batt_slate_mode \
            /sys/class/power_supply/battery/hv_charger_status \
            /sys/class/power_supply/battery/direct_charging_status \
            /sys/class/power_supply/battery/fg_asoc \
            /sys/class/power_supply/battery/batt_read_raw_soc \
            /sys/class/power_supply/battery/time_to_full_now \
            /sys/class/sec/ccic/water; do
    if grep -qx "$path" "$WORK/strings.txt"; then
        echo "PASS  $path"
    else
        echo "FAIL  $path missing from binary"
        fail=1
    fi
done

echo
echo "== forbidden MTK / Transsion / Treble-violation strings =="
for bad in /sys/devices/platform/charger/Pump_Express \
           /sys/devices/platform/charger/adapter_capacity \
           /sys/devices/platform/charger/bypass_charger \
           /sys/class/power_supply/tran-auto-test \
           /sys/class/power_supply/mtk-master-charger \
           /sys/devices/platform/odm/odm:tran_battery \
           11201000.usb0 \
           /system/bin/service \
           persist.sys.rianixia; do
    if grep -qF "$bad" "$WORK/strings.txt"; then
        echo "FAIL  forbidden string still present: $bad"
        fail=1
    else
        echo "PASS  absent: $bad"
    fi
done

echo
if [ "$fail" -eq 0 ]; then
    echo "ALL CHECKS PASSED"
else
    echo "SOME CHECKS FAILED"
fi
exit "$fail"
