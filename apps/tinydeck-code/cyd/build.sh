#!/bin/bash
# Build TinyDeck Code's CYD side with ESP-IDF v5.5.   ./build.sh merged -> ../release/Code-CYD.bin
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
# the classic CYD (esp32) in build/; the CYD-S3 (esp32s3) in build_s3/: ./build.sh s3
if [ "$1" = s3 ]; then
    idf.py -B build_s3 -D SDKCONFIG=sdkconfig.s3 -D IDF_TARGET=esp32s3 build
    exit
fi
idf.py -D IDF_TARGET=esp32 build
if [ "$1" = merged ]; then
    mkdir -p ../release
    (cd build && python -m esptool --chip esp32 merge_bin -o ../../release/Code-CYD.bin @flash_args)
fi
