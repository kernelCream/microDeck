#!/bin/bash
# Build GBDuo 2's CYD firmware with ESP-IDF v5.5 -> build/gbduo2_cyd.bin
#   ./build.sh            build
#   ./build.sh flash      build and flash (PORT=/dev/ttyUSB0; unplug the Cardputer first: shared 5 V)
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
[ -f build/CMakeCache.txt ] || idf.py set-target esp32 >/dev/null
idf.py build
case "$1" in
    flash) idf.py -p "${PORT:-/dev/ttyUSB0}" flash ;;
esac
