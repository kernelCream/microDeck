#!/bin/bash
# Puts Tandem on one core for good, in Home's place:
#   tools/install.sh core1|core2 [port] [--from FOLDER] [--no-backup] [--yes]
# --from: ready-made images (a release from GitHub, unpacked), not the ones built here.
# One core at a time, by its own USB port. It checks which board is there, saves the whole flash to backup/ first
# (tools/restore.sh puts that back: Home, its apps, Deck Link's chats, all of it), and asks before it writes.
set -e
HERE=$PWD
cd "$(dirname "$0")/.."
CORE=$1; PORT=/dev/ttyACM0; BACKUP=1; OK=; FROM=
[ $# = 0 ] || shift
while [ $# -gt 0 ]; do
    case $1 in
        --no-backup) BACKUP=;;
        --yes) OK=yes;;
        --from) FROM=$(cd "$HERE" && cd "${2:?--from needs a folder}" && pwd); shift;;
        -*) echo "What is $1? Nothing was written."; exit 1;;
        *) PORT=$1;;
    esac
    shift
done
case $CORE in
    core1) SIZE=0x800000; DIR=cardputer; BIN=tandem_core1.bin;;
    core2) SIZE=0x1000000; DIR=cyd; BIN=tandem_core2.bin;;
    *) sed -n 2,6p "$0"; exit 1;;
esac
[ -e "$PORT" ] || { echo "There's no board on $PORT."; exit 1; }
WHO=$(fuser "$PORT" 2>/dev/null | xargs) || true
[ -z "$WHO" ] || { echo "$PORT is in use: $(ps -o pid=,args= -p "${WHO// /,}"). Nothing was written."; exit 1; }
if [ -n "$FROM" ]; then
    [ -f "$FROM/$CORE/$BIN" ] && [ -f "$FROM/SHA256SUMS" ] || { echo "$FROM isn't an unpacked release of Tandem. Nothing was written."; exit 1; }
    (cd "$FROM" && sha256sum --quiet -c SHA256SUMS) || { echo "The files in $FROM aren't as they were made: download them again. Nothing was written."; exit 1; }
    IMAGES=$FROM/$CORE
else
    [ -f $DIR/build/$BIN ] || $DIR/build.sh
    IMAGES=$PWD/$DIR/build
fi
. tools/env.sh
IS=$(../../home/tinydeck-home/tools/which.sh "$PORT")
case $IS in cardputer) IS=core1;; cyd-s3) IS=core2;; *) IS="neither core";; esac
[ "$IS" = "$CORE" ] || { echo "The board on $PORT is $IS, not $CORE. Nothing was written."; exit 1; }
MAC=$(python -m esptool -p "$PORT" read_mac 2>/dev/null | sed -n 's/^MAC: *//p' | head -1 | tr -d ':')
echo "$CORE, $MAC, on $PORT."
echo "This replaces Home and its installed apps on this core. The settings Home keeps about the board stay."
[ "$OK" = yes ] || read -rp "Type yes to go on: " OK
[ "$OK" = yes ] || { echo "Nothing was written."; exit 1; }
if [ -n "$BACKUP" ]; then
    mkdir -p backup
    F=backup/$CORE-$MAC-$(date +%Y%m%d-%H%M%S).bin
    echo "Saving all of its flash to $F first (a few minutes)"
    python -m esptool --chip esp32s3 -p "$PORT" -b 921600 --after no_reset read_flash 0 $SIZE "$F"
    [ "$(stat -c %s "$F")" = $((SIZE)) ] || { echo "The backup is too short. Nothing was written."; exit 1; }
fi
cd "$IMAGES"
python -m esptool --chip esp32s3 -p "$PORT" -b 921600 --before default_reset --after hard_reset write_flash @flash_args
echo "Done. Both cores need Tandem: the other one next, if it doesn't have it yet."
