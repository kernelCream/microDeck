#!/bin/bash
# Builds both cores and lays Tandem out as an app for microDeck Home, to try it without replacing anything:
#   release/sdcard/tinydeck/apps/Tandem/{cardputer.bin,cyd-s3.bin,info.txt}
# Then, with Home on its home screen:   python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0
# A restart always goes back to Home. Its files are kept in Core 2's "storage" partition, in a folder of their own.
set -e
cd "$(dirname "$0")/.."
cardputer/build.sh
cyd/build.sh
D=release/sdcard/tinydeck/apps/Tandem
mkdir -p $D
cp cardputer/build/tandem_core1.bin $D/cardputer.bin
cp cyd/build/tandem_core2.bin $D/cyd-s3.bin
printf 'name=Tandem\ntagline=A small Linux-like desktop: windows, a shell, files, network tools\n' > $D/info.txt
for f in cardputer cyd-s3; do
    SIZE=$(stat -c %s $D/$f.bin)
    [ $SIZE -le 2097152 ] || { echo "$f.bin is $SIZE bytes: more than Home's 2 MB slot"; exit 1; }
done
ls -l $D
