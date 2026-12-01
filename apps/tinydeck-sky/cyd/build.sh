#!/bin/bash
# Build TinyDeck Sky's CYD side with ESP-IDF v5.5.   ./build.sh merged -> ../release/Sky-CYD.bin
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
idf.py build
if [ "$1" = merged ]; then
    mkdir -p ../release
    (cd build && python -m esptool --chip esp32 merge_bin -o ../../release/Sky-CYD.bin @flash_args)
fi
