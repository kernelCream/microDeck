#!/bin/bash
# Build dark116 for the Cardputer ADV with ESP-IDF v5.5 (~/esp/esp-idf, or $IDF_PATH).
#   ./build.sh            build
#   ./build.sh merged     also make release/dark116-Cardputer.bin (one image to write at 0x0)
set -e
cd "$(dirname "$0")"
IDF=${IDF_PATH:-$HOME/esp/esp-idf}
# shellcheck disable=SC1091
. "$IDF/export.sh" >/dev/null
idf.py build
if [ "$1" = merged ]; then
    mkdir -p release
    (cd build && python -m esptool --chip esp32s3 merge_bin -o ../release/dark116-Cardputer.bin @flash_args)
    echo "release/dark116-Cardputer.bin (write at 0x0)"
fi
