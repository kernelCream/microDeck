#!/bin/bash
# Build TinyDeck Keeper with ESP-IDF v5.5 (~/esp/esp-idf, or $IDF_PATH).
#   ./build.sh            build
#   ./build.sh flash      build and flash (PORT=/dev/ttyACM0 by default)
#   ./build.sh merged     build release/TinyDeckKeeper-CardputerADV.bin (one image to write at 0x0)
set -e
cd "$(dirname "$0")"
IDF=${IDF_PATH:-$HOME/esp/esp-idf}
# shellcheck disable=SC1091
. "$IDF/export.sh" >/dev/null
idf.py build
case "$1" in
    flash) idf.py -p "${PORT:-/dev/ttyACM0}" flash ;;
    merged)
        mkdir -p release
        (cd build && python -m esptool --chip esp32s3 merge_bin -o ../release/TinyDeckKeeper-CardputerADV.bin @flash_args)
        echo "release/TinyDeckKeeper-CardputerADV.bin (write at 0x0)" ;;
esac
