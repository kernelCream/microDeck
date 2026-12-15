#!/bin/bash
# Builds all three halves and lays out the SD app: release/sdcard/tinydeck/apps/Etsy/{cardputer.bin,cyd.bin,cyd-s3.bin,info.txt}
# (cyd.bin for the classic CYD, cyd-s3.bin for the CYD-S3: Home sends the one the attached CYD runs)
# Then, with TinyDeck Home on its home screen:  python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0
set -e
cd "$(dirname "$0")/.."
(cd cardputer && ~/.pio-venv/bin/pio run)
(cd cyd && ~/.pio-venv/bin/pio run -e cyd && ~/.pio-venv/bin/pio run -e cyd-s3)
D=release/sdcard/tinydeck/apps/Etsy
mkdir -p $D
cp cardputer/.pio/build/cardputer-adv/firmware.bin $D/cardputer.bin
cp cyd/.pio/build/cyd/firmware.bin $D/cyd.bin
cp cyd/.pio/build/cyd-s3/firmware.bin $D/cyd-s3.bin
printf 'name=Etsy\ntagline=Orders, payouts, Instagram\n' > $D/info.txt
ls -l $D
