#!/bin/bash
# Build GBDuo 2's CYD firmware with ESP-IDF v5.5
#   ./build.sh            the classic CYD (esp32)  -> build/gbduo2_cyd.bin
#   ./build.sh s3         the CYD-S3 (esp32s3)     -> build_s3/gbduo2_cyd.bin
#   ./build.sh flash      build and flash the classic CYD (PORT=/dev/ttyUSB0; unplug the Cardputer first: shared 5 V)
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
if [ "$1" = s3 ]; then
    idf.py -B build_s3 -D SDKCONFIG=sdkconfig.s3 -D IDF_TARGET=esp32s3 build
    exit
fi
[ -f build/CMakeCache.txt ] || idf.py set-target esp32 >/dev/null
idf.py build
case "$1" in
    flash) idf.py -p "${PORT:-/dev/ttyUSB0}" flash ;;
esac
