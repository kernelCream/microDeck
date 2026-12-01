#!/bin/sh
# Compile SnakeByte to .mpy bytecode (smaller + faster to load + less RAM) into build/
set -e
cd "$(dirname "$0")/.."
MPYC=tools/micropython/mpy-cross/build/mpy-cross
[ -x "$MPYC" ] || { echo "mpy-cross missing: run 'make -C tools/micropython/mpy-cross'"; exit 1; }
rm -rf build
mkdir -p build/pyos/lessons build/pyos/fonts build/pyos/games
for f in firmware/pyos/*.py firmware/pyos/lessons/*.py firmware/pyos/games/*.py; do
    case "$f" in *hal_sim.py) continue ;; esac
    rel=${f#firmware/}
    "$MPYC" -march=xtensawin -O1 -s "$rel" -o "build/${rel%.py}.mpy" "$f"
done
cp firmware/pyos/fonts/*.fnt build/pyos/fonts/
cp firmware/main.py build/main.py
echo "built: $(find build -type f | wc -l) files, $(du -sh build | cut -f1)"
