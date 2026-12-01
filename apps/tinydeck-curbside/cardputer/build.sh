#!/bin/bash
# Build CURBSIDE's Cardputer side with ESP-IDF v5.5 (~/esp/esp-idf, or $IDF_PATH).
#   ./build.sh            build -> build/curbside.bin
#   ./build.sh flash      build and flash on its own (PORT=/dev/ttyACM0 by default)
set -e
cd "$(dirname "$0")"
IDF=${IDF_PATH:-$HOME/esp/esp-idf}
# shellcheck disable=SC1091
. "$IDF/export.sh" >/dev/null
idf.py build
case "$1" in
    flash) idf.py -p "${PORT:-/dev/ttyACM0}" flash ;;
esac
