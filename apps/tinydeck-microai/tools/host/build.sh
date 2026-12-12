#!/bin/bash
# Builds the PC preview against TinyDeck Home's LovyanGFX (and its prebuilt PC library).
#   ./build.sh && ./build/preview <chat|thinking|empty|code|settings|key|long>   -> out/<scene>.ppm
set -e
cd "$(dirname "$0")"
HOME_DIR=../../../../home/tinydeck-home
mkdir -p build out
g++ -std=c++17 -O1 -w -DLGFX_LINUX_FB -DLGFX_USE_V1 -I$HOME_DIR/cardputer/components/LovyanGFX/src -I../../shared \
    -o build/preview preview.cpp $HOME_DIR/tools/host/build/liblgfx.a -lpthread
