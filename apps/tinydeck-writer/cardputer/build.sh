#!/bin/bash
# Build TinyDeck Writer's Cardputer side with ESP-IDF v5.5.   ./build.sh merged -> ../release/Writer-CardputerADV.bin
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
idf.py build
if [ "$1" = merged ]; then
    mkdir -p ../release
    (cd build && python -m esptool --chip esp32s3 merge_bin -o ../../release/Writer-CardputerADV.bin @flash_args)
fi
