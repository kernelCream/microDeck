#!/bin/bash
# Builds both halves and puts them where TinyDeck Home looks for SD apps:
#   release/sdcard/tinydeck/apps/Curbside/{cardputer.bin, cyd.bin, info.txt}
# Then, with Home on its home screen:
#   ~/Documents/esp32/tools/venv/bin/python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0
set -e
cd "$(dirname "$0")/.."
cardputer/build.sh
cyd/build.sh
D=release/sdcard/tinydeck/apps/Curbside
mkdir -p "$D"
cp cardputer/build/curbside.bin "$D/cardputer.bin"
cp cyd/build/curbside_cyd.bin "$D/cyd.bin"
printf 'Name=Curbside\ntagline=Parking, with real physics: twenty lots to master\n' > "$D/info.txt"
ls -l "$D"
