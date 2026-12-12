#!/bin/bash
# Builds both halves and lays out the SD card:
#   release/sdcard/tinydeck/apps/MicroKnowledge/{cardputer.bin,cyd.bin,info.txt}   the app
#   release/sdcard/knowledge/   the starter library (reference, courses, decks)
#   release/sdcard/notes/       a welcome note
# Then, with TinyDeck Home on its home screen:  python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0
# (push.py only adds and replaces files: your notes, progress and own decks stay.)
set -e
cd "$(dirname "$0")/.."
(cd cardputer && ./build.sh)
(cd cyd && ~/.pio-venv/bin/pio run -e cyd)
rm -rf release/sdcard
D=release/sdcard/tinydeck/apps/MicroKnowledge
mkdir -p $D
cp cardputer/build/knowledge.bin $D/cardputer.bin
cp cyd/.pio/build/cyd/firmware.bin $D/cyd.bin
printf 'name=MicroKnowledge\ntagline=An offline library: encyclopedia, notes, courses, guides, flash cards\n' > $D/info.txt
cp -r content/knowledge release/sdcard/knowledge
cp -r content/notes release/sdcard/notes
SIZE=$(stat -c %s $D/cyd.bin)
[ $SIZE -lt 786432 ] || { echo "cyd.bin is $SIZE bytes: more than the CYD's 768 KB slot"; exit 1; }
ls -l $D
du -sh release/sdcard/knowledge
