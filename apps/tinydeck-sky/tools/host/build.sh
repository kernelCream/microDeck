#!/bin/bash
set -e
cd "$(dirname "$0")"
R=../..
g++ -O2 -g -std=c++17 -Wall -Wno-unused-function -I $R/shared -I $R/third_party/astronomy view.cpp $R/shared/sky_render.cpp $R/shared/sky_astro.cpp -x c $R/third_party/astronomy/astronomy.c -o view -lm
echo built
