#!/bin/bash
# Builds the PC tools against TinyDeck Home's LovyanGFX (and its prebuilt PC library):
#   build/preview <pack dir> <scene>     both screens of a scene (out/<scene>.ppm)
#   build/mapview <pack dir> <lat> <lon> <zoom> [night]    the CYD's map anywhere, with timing
#   build/searchtest <pack dir> <query>...                 search as the Cardputer does
#   build/hiketest <pack dir>                              hikes made up along its trails, checked
set -e
cd "$(dirname "$0")"
HOME_DIR=../../../../home/tinydeck-home
mkdir -p build out
g++ -std=c++17 -O1 -w -DLGFX_LINUX_FB -DLGFX_USE_V1 -I$HOME_DIR/cardputer/components/LovyanGFX/src -I../../shared \
    -o build/preview preview.cpp ../../cardputer/main/pack.cpp $HOME_DIR/tools/host/build/liblgfx.a -lpthread
g++ -std=c++17 -O2 -Wall -Wno-unused-function -I../../shared -o build/mapview mapview.cpp
g++ -std=c++17 -O2 -Wall -I../../shared -o build/searchtest searchtest.cpp
g++ -std=c++17 -O2 -Wall -I../../shared -o build/hiketest hiketest.cpp
