#!/bin/bash
# Build UMBRA's Cardputer side with ESP-IDF v5.5 (~/esp/esp-idf, or $IDF_PATH).
#   ./build.sh            build
#   ./build.sh merged     release/UMBRA-CardputerADV.bin (one image to write at 0x0, on its own)
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
idf.py build
case "$1" in
    merged)
        mkdir -p ../release
        (cd build && python -m esptool --chip esp32s3 merge_bin -o ../../release/UMBRA-CardputerADV.bin @flash_args)
        echo "release/UMBRA-CardputerADV.bin (write at 0x0)" ;;
esac
