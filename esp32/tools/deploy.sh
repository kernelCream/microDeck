#!/bin/sh
# Copy SnakeByte onto a Cardputer that already runs MicroPython.
#   tools/deploy.sh            -> compiled .mpy (recommended)
#   tools/deploy.sh --source   -> plain .py files (handy if you want to hack on the OS itself)
# Set PORT=/dev/ttyACM0 if auto-detection picks the wrong device.
set -e
cd "$(dirname "$0")/.."
PORT=${PORT:-auto}
command -v mpremote >/dev/null || { echo "Install mpremote first:  pip install mpremote"; exit 1; }
if [ "$1" = "--source" ]; then
    rm -rf build && mkdir -p build
    cp -r firmware/pyos build/pyos && rm -f build/pyos/hal_sim.py
    find build -name '__pycache__' -prune -exec rm -rf {} +
    cp firmware/main.py build/
else
    tools/build.sh
fi
echo "Removing old SnakeByte files from the device (your save file is kept)..."
mpremote connect "$PORT" exec "
import os
def rm(p):
    try:
        if os.stat(p)[0] & 0x4000:
            for n in os.listdir(p): rm(p + '/' + n)
            os.rmdir(p)
        else: os.remove(p)
    except OSError: pass
rm('/pyos')
" || true
echo "Copying files..."
mpremote connect "$PORT" fs cp -r build/pyos : + fs cp build/main.py :main.py
echo "Done! Resetting the Cardputer..."
mpremote connect "$PORT" reset
