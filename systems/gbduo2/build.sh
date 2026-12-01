#!/bin/bash
# GBDuo 2: both firmwares, and one image for each chip in release/.
#   ./build.sh            build both, write release/GBDuo2-CardputerADV.bin and release/GBDuo2-CYD.bin
#   ./build.sh test       the PC tests (lockstep over a lossy link, the CYD's picture) and the CYD under QEMU
set -e
cd "$(dirname "$0")"
if [ "$1" = test ]; then
    tools/host/build.sh
    R=$(cd ../../data/gbroms && pwd)
    for r in ucity.gbc cpu_instrs.gb libbet.gb dmg-acid2.gb; do
        [ -f $R/$r ] && tools/host/build/lockstep $R/$r 1200 4 2>/dev/null
    done
    (cd tools/host && ./build/cydshot $R/cgb-acid2.gbc 120 0 >/dev/null && echo "cydshot: picture runs match")
    tools/qemu-cyd.sh | grep -E "@@ (PASS|FAIL)"
    exit 0
fi
cardputer/build.sh >/dev/null
cyd/build.sh >/dev/null
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
mkdir -p release
(cd cardputer/build && python -m esptool --chip esp32s3 merge_bin -o ../../release/GBDuo2-CardputerADV.bin @flash_args >/dev/null)
(cd cyd/build && python -m esptool --chip esp32 merge_bin -o ../../release/GBDuo2-CYD.bin @flash_args >/dev/null)
ls -l release/
echo "Cardputer: esptool --chip esp32s3 -p /dev/ttyACM0 write-flash 0x0 release/GBDuo2-CardputerADV.bin"
echo "CYD (Cardputer unplugged): esptool --chip esp32 -p /dev/ttyUSB0 write-flash 0x0 release/GBDuo2-CYD.bin"
