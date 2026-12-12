#!/bin/bash
# Builds both halves and lays out the SD app: release/sdcard/tinydeck/apps/Maps/{cardputer.bin,cyd.bin,cyd-s3.bin,info.txt}
# (cyd.bin for the classic CYD, cyd-s3.bin for the CYD-S3: Home sends the one the attached CYD runs)
# (the city packs are made apart, by tools/mkmap.py, into release/sdcard/maps/<City>).
# Then, with TinyDeck Home on its home screen:
#   ~/Documents/esp32/tools/venv/bin/python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0
set -e
cd "$(dirname "$0")/.."
(cd cardputer && ./build.sh)
(cd cyd && ~/.pio-venv/bin/pio run -e cyd && ~/.pio-venv/bin/pio run -e cyd-s3)
D=release/sdcard/tinydeck/apps/Maps
mkdir -p $D
cp cardputer/build/maps.bin $D/cardputer.bin
cp cyd/.pio/build/cyd/firmware.bin $D/cyd.bin
cp cyd/.pio/build/cyd-s3/firmware.bin $D/cyd-s3.bin
printf 'name=Maps\ntagline=Offline city maps: search below, the map on top\n' > $D/info.txt
ls -l $D
du -sh release/sdcard/maps/* 2>/dev/null || echo "no city packs yet: tools/mkmap.py atlanta"
