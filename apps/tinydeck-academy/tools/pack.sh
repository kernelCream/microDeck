#!/bin/bash
# Builds both halves and lays out the SD app: release/sdcard/tinydeck/apps/Academy/{cardputer.bin,cyd.bin,info.txt}
# Then, with TinyDeck Home on its home screen:  python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0
# The courses themselves (data/academy/pack/academy, a few GB) go onto the card's top level as /academy,
# copied with the card in the PC.
set -e
cd "$(dirname "$0")/.."
(cd cardputer && ./build.sh >/dev/null)
(cd cyd && ./build.sh >/dev/null && ./build.sh s3 >/dev/null)
D=release/sdcard/tinydeck/apps/Academy
mkdir -p $D
cp cardputer/build/academy.bin $D/cardputer.bin
cp cyd/build/academy_cyd.bin $D/cyd.bin
cp cyd/build_s3/academy_cyd.bin $D/cyd-s3.bin   # the CYD-S3's half (Home sends the one the attached CYD runs)
printf 'name=Academy\ntagline=Thousands of free courses, offline\n' > $D/info.txt
ls -l $D
