#!/bin/bash
# Builds both halves and lays out the SD app: release/sdcard/tinydeck/apps/Notes/{cardputer.bin,cyd.bin,info.txt}
# Then, with TinyDeck Home on its home screen:  python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0
set -e
cd "$(dirname "$0")/.."
(cd cardputer && ./build.sh)
(cd cyd && ~/.pio-venv/bin/pio run -e cyd)
D=release/sdcard/tinydeck/apps/Notes
mkdir -p $D
cp cardputer/build/notes.bin $D/cardputer.bin
cp cyd/.pio/build/cyd/firmware.bin $D/cyd.bin
printf 'name=Notes\ntagline=Quick notes and checklists, big on the top screen\n' > $D/info.txt
ls -l $D
