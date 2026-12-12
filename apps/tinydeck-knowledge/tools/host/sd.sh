#!/bin/bash
# A fresh SD card for the simulation: out/sd with the starter library, sample notes, and the encyclopedia
# (TinyDeck Wiki's pack from data/wikidata, linked, if it's there).
set -e
cd "$(dirname "$0")"
rm -rf out/sd && mkdir -p out/sd
cp -r ../../content/knowledge out/sd/knowledge
cp -r ../../content/notes out/sd/notes
W=../../../../data/wikidata/out/wiki
[ -d $W/simple ] && mkdir -p out/sd/wiki && ln -s "$(realpath $W/simple)" out/sd/wiki/simple
echo out/sd
