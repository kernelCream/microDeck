#!/bin/bash
# Which board is on the port? The Cardputer and the CYD-S3 are both ESP32-S3s on /dev/ttyACM0, so check
# before writing anything:   tools/which.sh [port]   -> "cardputer", "cyd-s3", "cyd" (classic) or "unknown"
#   the Cardputer ADV: 8 MB flash inside the chip ("Embedded Flash 8MB")
#   the CYD-S3 (Hosyond): 16 MB flash outside it, 8 MB PSRAM inside ("Embedded PSRAM 8MB")
#   the classic CYD: an ESP32 on a CH340 (/dev/ttyUSB0)
P=${1:-/dev/ttyACM0}
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null 2>&1
OUT=$(python -m esptool -p "$P" read_mac 2>&1)
if echo "$OUT" | grep -q "Embedded Flash 8MB"; then echo cardputer
elif echo "$OUT" | grep -q "Embedded PSRAM 8MB"; then echo cyd-s3
elif echo "$OUT" | grep -q "Chip is ESP32-D0WD"; then echo cyd
else echo unknown; fi
