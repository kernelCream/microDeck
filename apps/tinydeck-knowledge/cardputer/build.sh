#!/bin/bash
# Build MicroKnowledge's Cardputer side with ESP-IDF v5.5.
#   ./build.sh          build (build/knowledge.bin is the SD app's cardputer.bin)
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
idf.py build
