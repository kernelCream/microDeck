#!/bin/bash
# MicroKnowledge on the PC: both chips' code together, driven by a script of keys, both screens saved
# as pictures. Uses TinyDeck Home's LovyanGFX PC library.
#   ./build.sh && ./build/sim sd 't:photo' 'w:400' 's:search' 'k:enter' 'w:300' 's:article'
set -e
cd "$(dirname "$0")"
R=../..
HOME_DIR=$R/../../home/tinydeck-home
mkdir -p build out
[ -f build/mz.o ] || gcc -O1 -c -o build/mz.o -I$R/third_party/miniz $R/third_party/miniz/mz.c
g++ -std=c++17 -O1 -g $SAN -Wall -Wno-unused-function -Wno-missing-field-initializers -Wno-sign-compare -Wno-parentheses \
    -DLGFX_LINUX_FB -DLGFX_USE_V1 -I$HOME_DIR/cardputer/components/LovyanGFX/src -I$R/shared -I$R/cardputer/main -I$R/third_party/miniz \
    -o build/sim sim.cpp $R/shared/ai_font.cpp $R/shared/kn_app.cpp $R/shared/kn_pages.cpp $R/shared/kn_lib.cpp $R/shared/wdata.cpp build/mz.o \
    $HOME_DIR/tools/host/build/liblgfx.a -lpthread
echo built
