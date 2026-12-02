#!/bin/bash
# Build TinyDeck Academy's Cardputer side with ESP-IDF v5.5 -> build/academy.bin
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
idf.py build
