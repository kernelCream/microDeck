#!/bin/bash
# The Academy app on the PC: tools/host/ui ROOT steps... (ROOT holds academy/, the pack)
set -e
cd "$(dirname "$0")"
R=../..
CXX="g++ -std=c++17 -O1 -g $SAN -Wall -Wno-unused-function -Wno-unused-variable -Wno-missing-field-initializers -I$R/shared -I$R/cardputer/main -I$R/third_party/stb -I$R/third_party/miniz -DFONTDIR=\"$R/cyd/main/fonts\""
[ -f mz.o ] || gcc -O1 -c -o mz.o -I$R/third_party/miniz $R/third_party/miniz/mz.c
$CXX -DNO_MAIN -o ui ui.cpp shot.cpp memtrack.cpp $R/shared/doc.cpp $R/shared/layout.cpp $R/shared/view.cpp $R/shared/render.cpp $R/shared/gfx.cpp $R/shared/ui_font.cpp $R/shared/adata.cpp $R/shared/academy.cpp mz.o
echo built
