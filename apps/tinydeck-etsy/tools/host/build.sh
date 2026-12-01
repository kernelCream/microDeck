#!/bin/bash
# Builds and runs the CYD preview on the PC: out/*.ppm (and .png when Python's PIL is there).
# Uses TinyDeck Home's LovyanGFX build for the PC (home/tinydeck-home/tools/host/build_lgfx.sh).
set -e
cd "$(dirname "$0")"
HOME_HOST=../../../../home/tinydeck-home/tools/host
mkdir -p build out
g++ -std=c++17 -O1 -w -DLGFX_LINUX_FB -DLGFX_USE_V1 -I$HOME_HOST/../../cardputer/components/LovyanGFX/src -I../../shared \
    -o build/preview preview.cpp $HOME_HOST/build/liblgfx.a -lpthread
./build/preview
python3 -c "
import glob
from PIL import Image
for p in glob.glob('out/*.ppm'): Image.open(p).save(p[:-4] + '.png')
" 2>/dev/null || true
