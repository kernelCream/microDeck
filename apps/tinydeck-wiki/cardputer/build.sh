#!/bin/bash
# Build TinyDeck Wiki's Cardputer side with ESP-IDF v5.5.   ./build.sh merged -> ../release/Wiki-CardputerADV.bin
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
idf.py build
# the Ask app: the same, opening on Ask (tools in Home's SD Apps list it as its own app)
idf.py -B build_ask -DASK_APP=1 build
if [ "$1" = merged ]; then
    mkdir -p ../release
    (cd build && python -m esptool --chip esp32s3 merge_bin -o ../../release/Wiki-CardputerADV.bin @flash_args)
    (cd build_ask && python -m esptool --chip esp32s3 merge_bin -o ../../release/Ask-CardputerADV.bin @flash_args)
fi
