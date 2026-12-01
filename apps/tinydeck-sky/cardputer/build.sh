#!/bin/bash
# Build TinyDeck Sky's Cardputer side with ESP-IDF v5.5.
#   ./build.sh          build
#   ./build.sh merged   ../release/Sky-CardputerADV.bin (one image at 0x0, on its own)
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
idf.py build
if [ "$1" = merged ]; then
    mkdir -p ../release
    (cd build && python -m esptool --chip esp32s3 merge_bin -o ../../release/Sky-CardputerADV.bin @flash_args)
fi
