#!/bin/bash
# Builds LovyanGFX for the PC (sprites only, no display) into build/liblgfx.a, for the screen previews.
set -e
cd "$(dirname "$0")"
L=../../cardputer/components/LovyanGFX/src
mkdir -p build/lgfx && cd build/lgfx
SRCS="$(find ../../$L/lgfx/v1 -maxdepth 1 -name '*.cpp') $(find ../../$L/lgfx/v1/misc ../../$L/lgfx/v1/panel -name '*.cpp') $(find ../../$L/lgfx/v1/platforms/framebuffer -name '*.cpp')"
for f in $SRCS; do g++ -std=c++17 -O1 -w -DLGFX_LINUX_FB -I../../$L -c "$f" -o "$(basename "$f" .cpp).o" & done; wait
for f in ../../$L/lgfx/utility/*.c; do gcc -O1 -w -DLGFX_LINUX_FB -I../../$L -c "$f"; done
ar rcs ../liblgfx_part.a *.o
# the CJK fonts are not wanted on the PC: empty stand-ins (the symbol list is in efont_symbols.txt)

cp ../../efont_symbols.txt missing.txt
(echo '#include <stdint.h>'; while read -r s; do echo "const uint8_t $s[8] = {0};"; done < missing.txt) > stubs.c
gcc -c stubs.c -o stubs.o
ar rcs ../liblgfx.a *.o
echo "build/liblgfx.a"
