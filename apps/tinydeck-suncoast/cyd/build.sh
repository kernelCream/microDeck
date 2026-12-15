#!/bin/bash
# Build SUNCOAST's CYD side with ESP-IDF v5.5.   ./build.sh merged -> ../release/Suncoast-CYD.bin
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
if [ "$1" = s3 ]; then   # the CYD-S3 half -> build_s3/ (cyd-s3.bin in the SD app)
    idf.py -B build_s3 -D SDKCONFIG=sdkconfig.s3 -D IDF_TARGET=esp32s3 build
    exit
fi
[ -f build/CMakeCache.txt ] || idf.py set-target esp32 >/dev/null
idf.py build
if [ "$1" = merged ]; then
    mkdir -p ../release
    (cd build && python -m esptool --chip esp32 merge_bin -o ../../release/Suncoast-CYD.bin @flash_args)
fi
