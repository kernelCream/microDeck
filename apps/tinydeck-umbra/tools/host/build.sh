#!/bin/bash
# Builds the PC harness (the real game + renderer). Run from anywhere.
set -e
cd "$(dirname "$0")"
R=../..
g++ -O2 -g -std=c++17 -Wall -Wno-unused-function -Wno-missing-field-initializers -I $R/shared -I $R/cardputer/main \
    play.cpp $R/cardputer/main/game.cpp $R/shared/render.cpp -o play -lm
echo built tools/host/play
