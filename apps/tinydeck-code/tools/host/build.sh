#!/bin/bash
set -e
cd "$(dirname "$0")"
R=../..
g++ -O1 -g -std=c++17 -Wall -Wno-unused-function -fsanitize=address,undefined -I $R/shared shot.cpp $R/shared/editor.cpp $R/shared/view_build.cpp $R/shared/view_render.cpp $R/shared/layout.cpp $R/shared/code_font.cpp -o shot
