#!/bin/bash
set -e
cd "$(dirname "$0")"
R=../..
g++ -O2 -g -std=c++17 -Wall -Wno-unused-function -I $R/shared view.cpp $R/shared/aqua_render.cpp $R/shared/aqua_scene.cpp $R/shared/aqua_sim.cpp -o view -lm
echo built
