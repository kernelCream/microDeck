#!/bin/bash
# GBDuo 2 as a TinyDeck Home SD app: builds both halves and lays out the card's files in release/sdcard
# (tinydeck/apps/GBDuo2/{cardputer.bin, cyd.bin, cyd-s3.bin, info.txt} and the /gbduo how-to).
# (cyd.bin for the classic CYD, cyd-s3.bin for the CYD-S3: Home sends the one the attached CYD runs)
# Then, with Home on its home screen:
#   ~/Documents/microDeck/esp32/tools/venv/bin/python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0
set -e
cd "$(dirname "$0")/.."
cardputer/build.sh >/dev/null
cyd/build.sh >/dev/null
cyd/build.sh s3 >/dev/null
D=release/sdcard/tinydeck/apps/GBDuo2
mkdir -p "$D" release/sdcard/gbduo/guides/examples
cp cardputer/build/gbduo2.bin "$D/cardputer.bin"
cp cyd/build/gbduo2_cyd.bin "$D/cyd.bin"
cp cyd/build_s3/gbduo2_cyd.bin "$D/cyd-s3.bin"
printf 'name=GBDuo 2\ntagline=Game Boy & Color: the game on the big screen\n' > "$D/info.txt"
cp sdcard/gbduo/guides/HOW-TO.txt release/sdcard/gbduo/guides/
cp sdcard/gbduo/guides/examples/* release/sdcard/gbduo/guides/examples/
# The cartridges go after each half in Home's "sd" slots: Pokemon Crystal (2 MB) needs the CYD half
# to stay within 256 KB (the CYD's "sd" slot is 768 KB, then 1600 KB of "gbcart"). The CYD-S3 keeps
# them in its own 4 MB "gbcart".
cyd=$(stat -c %s "$D/cyd.bin")
room=$(( 0x400000 - 0x1B0000 - ((cyd + 0xFFFF) / 0x10000) * 0x10000 ))
echo "cyd.bin $cyd B: $((room / 1024)) KB for cartridges on the CYD"
[ $room -ge $((2048 * 1024)) ] || echo "WARNING: under 2 MB: Pokemon Crystal will not fit on the CYD"
find release/sdcard -type f | sort
