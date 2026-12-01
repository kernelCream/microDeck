#!/bin/sh
# Flash the frozen SnakeByte firmware image (built by tools/build_firmware.sh) at 0x0.
# Put the Cardputer in download mode first: hold G0 (the top button) while plugging in USB.
# Your progress is whatever save file was baked into the image.
set -e
cd "$(dirname "$0")/.."
PORT=${PORT:-/dev/ttyACM0}
IMG=${1:-release/SnakeByte-CardputerADV-frozen.bin}
[ -f "$IMG" ] || { echo "no image: run tools/build_firmware.sh first"; exit 1; }
ESPTOOL=$(command -v esptool.py || command -v esptool || echo tools/venv/bin/esptool.py)
"$ESPTOOL" --chip esp32s3 --port "$PORT" --baud 460800 write_flash 0x0 "$IMG"
echo "Done. Unplug and plug the Cardputer back in (or press reset) to start SnakeByte."
