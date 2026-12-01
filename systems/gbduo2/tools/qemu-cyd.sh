#!/bin/bash
# The CYD firmware's self-test in Espressif's QEMU (ESP32): the real follower, video pipeline, flash cache
# and tasks, driven by a leader over a loopback (cyd/main/selftest.cpp). Prints @@ lines, PASS or FAIL.
#   ICOUNT=0 ./qemu-cyd.sh     one instruction = 2^0 ns of virtual time (frame times read as instructions;
#                              QEMU runs the two cores in turn, so each sees the other's work: upper bounds).
#   ICOUNT=2 ./qemu-cyd.sh     4 ns an instruction: about a 240 MHz ESP32 at one instruction a cycle
set -e
cd "$(dirname "$0")/../cyd"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
B=build-qemu
idf.py -B $B -DGBD_SELFTEST=1 -DSDKCONFIG=$B/sdkconfig -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.qemu" \
    set-target esp32 >/dev/null 2>&1 || true
idf.py -B $B -DGBD_SELFTEST=1 -DSDKCONFIG=$B/sdkconfig -DSDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.qemu" build >$B.log 2>&1 \
    || { grep -E "error|FAILED" $B.log | head -20; exit 1; }
(cd $B && python -m esptool --chip esp32 merge_bin --fill-flash-size 4MB -o flash.bin @flash_args >/dev/null)
Q=$(ls -d ~/.espressif/qemu-libs/qemu/bin 2>/dev/null || ls -d ~/.espressif/tools/qemu-xtensa/*/qemu/bin)
export LD_LIBRARY_PATH=$(dirname "$(find ~/.espressif/qemu-libs/root -name 'libslirp.so.0' 2>/dev/null | head -1)"):$LD_LIBRARY_PATH
IC=""
[ -n "$ICOUNT" ] && IC="-icount shift=$ICOUNT"
rm -f $B/qemu.txt
timeout ${TIMEOUT:-900} "$Q/qemu-system-xtensa" -nographic -machine esp32 -drive file=$B/flash.bin,if=mtd,format=raw \
    $IC -serial file:$B/qemu.txt -monitor none &
P=$!
while kill -0 $P 2>/dev/null; do sleep 2; grep -q "@@END\|Guru\|abort()\|Backtrace" $B/qemu.txt 2>/dev/null && break; done
sleep 1
kill $P 2>/dev/null || true
grep -E "@@|Guru|abort|Backtrace|assert" $B/qemu.txt || tail -20 $B/qemu.txt
