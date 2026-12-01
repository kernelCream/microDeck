#!/bin/bash
# Build CURBSIDE's CYD side with ESP-IDF v5.5 -> build/curbside_cyd.bin
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
idf.py build
