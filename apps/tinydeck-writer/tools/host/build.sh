#!/bin/bash
# The PC builds: shot (the CYD's picture), ui (the Cardputer's screen), test (files round trip)
set -e
cd "$(dirname "$0")"
R=../..
CXX="g++ -std=c++17 -O1 -g $SAN -Wall -Wno-unused-function -Wno-unused-variable -Wno-missing-field-initializers -I$R/shared -I$R/third_party/stb -I$R/third_party/miniz -DFONTDIR=\"$R/cyd/main/fonts\""
SH="$R/shared/doc.cpp $R/shared/layout.cpp $R/shared/view.cpp $R/shared/render.cpp"
FI="$R/shared/xml.cpp $R/shared/files.cpp $R/shared/files_odt.cpp $R/shared/files_docx.cpp $R/shared/files_pdf.cpp"
[ -f mz.o ] || gcc -O1 -c -o mz.o -I$R/third_party/miniz $R/third_party/miniz/mz.c
$CXX -o shot shot.cpp $SH
$CXX -o ftest ftest.cpp $SH $FI mz.o
UI="$R/shared/app.cpp $R/shared/ui.cpp $R/shared/gfx.cpp $R/shared/ui_font.cpp $R/shared/spell.cpp"
$CXX -I$R/cardputer/main -DSPELL=\"$R/cardputer/main/data/spell.bin\" -DNO_MAIN -o ui ui.cpp shot.cpp $SH $FI $UI mz.o
echo built
