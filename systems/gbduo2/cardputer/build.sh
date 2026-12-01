#!/bin/bash
# Build GBDuo 2's Cardputer firmware with ESP-IDF v5.5 (~/esp/esp-idf, or $IDF_PATH).
#   ./build.sh            build
#   ./build.sh flash      build and flash (PORT=/dev/ttyACM0 by default)
#   ./build.sh merged     ../release/GBDuo2-CardputerADV.bin, one image to write at 0x0
set -e
cd "$(dirname "$0")"
IDF=${IDF_PATH:-$HOME/esp/esp-idf}
# shellcheck disable=SC1091
. "$IDF/export.sh" >/dev/null
[ -f build/CMakeCache.txt ] || idf.py set-target esp32s3 >/dev/null
idf.py build
case "$1" in
    flash) idf.py -p "${PORT:-/dev/ttyACM0}" flash ;;
    merged)
        mkdir -p ../release
        (cd build && python -m esptool --chip esp32s3 merge_bin -o ../../release/GBDuo2-CardputerADV.bin @flash_args)
        echo "release/GBDuo2-CardputerADV.bin (write at 0x0)" ;;
esac
