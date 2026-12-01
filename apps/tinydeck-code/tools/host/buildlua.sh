#!/bin/bash
set -e
cd "$(dirname "$0")"
R=../..
LUA=$(ls $R/third_party/lua/*.c | grep -vE '/(lua|luac|linit|loslib|liolib|loadlib|ldblib)\.c$')
mkdir -p obj
for f in $LUA; do o=obj/$(basename $f .c).o; [ $o -nt $f ] || gcc -O1 -g -DLUA_32BITS=1 -c $f -o $o; done
g++ -O1 -g -std=c++17 -DHOST_TEST -DLUA_32BITS=1 -fsanitize=address,undefined -Wno-unused-function \
  -I stub -I $R/cardputer/main -I $R/shared -I $R/third_party/lua \
  runlua.cpp stub/stubs.cpp $R/cardputer/main/luart.cpp $R/cardputer/main/gfx.cpp \
  $R/shared/view_render.cpp $R/shared/layout.cpp $R/shared/code_font.cpp obj/*.o -o runlua -lm
