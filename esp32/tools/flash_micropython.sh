#!/bin/sh
# Flash MicroPython v1.29.0 for the ESP32-S3 onto the Cardputer ADV (erases the chip!).
# Put the Cardputer in download mode first: hold G0 (top button) while plugging in USB
# (or hold G0 and tap the reset button).
set -e
cd "$(dirname "$0")/.."
PORT=${PORT:-/dev/ttyACM0}
FW=ESP32_GENERIC_S3-20260824-v1.29.0.bin
command -v esptool.py >/dev/null || command -v esptool >/dev/null || { echo "Install esptool first:  pip install esptool"; exit 1; }
ESPTOOL=$(command -v esptool.py || command -v esptool)
mkdir -p tools/firmware
[ -f "tools/firmware/$FW" ] || curl -L -o "tools/firmware/$FW" "https://micropython.org/resources/firmware/$FW"
"$ESPTOOL" --chip esp32s3 --port "$PORT" erase_flash
"$ESPTOOL" --chip esp32s3 --port "$PORT" --baud 460800 write_flash -z 0 "tools/firmware/$FW"
echo "MicroPython flashed. Press the reset button, then run: tools/deploy.sh"
