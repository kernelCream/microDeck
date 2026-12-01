#!/bin/sh
# Run SnakeByte in the desktop simulator with a key script; screenshots land in sim/out/*.png
# SIM_EXT=1 adds the simulated CYD second screen: shots also save *_ext.png (320x240), and the
# heap grows to 600K for the CYD's own 150 KB picture (on the device that RAM is on the CYD).
cd "$(dirname "$0")/.."
rm -f sim/out/*.raw sim/out/*.png
HEAP=400K; [ -n "$SIM_EXT" ] && HEAP=600K
SIM_SCRIPT="$1" SIM_OUT=sim/out timeout ${2:-60} tools/micropython/ports/unix/build-sim/micropython-sim -X heapsize=$HEAP firmware/main.py
python3 tools/shot2png.py sim/out
