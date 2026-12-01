#!/bin/bash
# The CYD's cost per emulated frame, in instructions, on Espressif's QEMU (ESP32, -icount shift=0).
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
[ -f build/CMakeCache.txt ] || idf.py set-target esp32 >/dev/null
idf.py build >build.log 2>&1 || { tail -30 build.log; exit 1; }
(cd build && python -m esptool --chip esp32 merge_bin --fill-flash-size 4MB -o flash.bin @flash_args >/dev/null)
Q=$(ls -d ~/.espressif/qemu-libs/qemu/bin 2>/dev/null || ls -d ~/.espressif/tools/qemu-xtensa/*/qemu/bin)
export LD_LIBRARY_PATH=$(dirname "$(find ~/.espressif/qemu-libs/root -name 'libslirp.so.0' 2>/dev/null | head -1)"):$LD_LIBRARY_PATH
rm -f build/qemu.txt
timeout ${TIMEOUT:-1200} "$Q/qemu-system-xtensa" -nographic -machine esp32 -drive file=build/flash.bin,if=mtd,format=raw \
    -icount shift=0 -serial file:build/qemu.txt -monitor none &
P=$!
while kill -0 $P 2>/dev/null; do sleep 3; grep -q "@@END" build/qemu.txt 2>/dev/null && break; done
kill $P 2>/dev/null || true
grep "@@" build/qemu.txt
