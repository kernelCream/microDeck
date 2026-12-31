#!/bin/bash
# Builds Core 1's half with ESP-IDF v5.5 (~/esp/esp-idf, or $IDF_PATH) into build/tandem_core1.bin.
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null 2>&1
exec idf.py "${@:-build}"
