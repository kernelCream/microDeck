#!/bin/bash
# Clears what the system before Tandem left on a core, after tools/install.sh:
#   tools/clean.sh core1|core2 [port] [--from FOLDER] [--yes]      (--from: as it was installed)
# The old programs (in the space beside Tandem's), and the old settings, which it lists before it asks. It never touches the
# SD card, Tandem's own files and settings, or what Core 2 knows about its panel. The settings are saved to backup/ first.
set -e
HERE=$PWD
cd "$(dirname "$0")/.."
CORE=$1; PORT=/dev/ttyACM0; OK=; FROM=
[ $# = 0 ] || shift
while [ $# -gt 0 ]; do
    case $1 in --yes) OK=yes;; --from) FROM=$(cd "$HERE" && cd "${2:?--from needs a folder}" && pwd); shift;; -*) echo "What is $1? Nothing was erased."; exit 1;; *) PORT=$1;; esac
    shift
done
case $CORE in core1) DIR=cardputer; BIN=tandem_core1.bin;; core2) DIR=cyd; BIN=tandem_core2.bin;; *) sed -n 2,5p "$0"; exit 1;; esac
IMAGES=${FROM:+$FROM/$CORE}; IMAGES=${IMAGES:-$PWD/$DIR/build}
[ -e "$PORT" ] || { echo "There's no board on $PORT."; exit 1; }
WHO=$(fuser "$PORT" 2>/dev/null | xargs) || true
[ -z "$WHO" ] || { echo "$PORT is in use: $(ps -o pid=,args= -p "${WHO// /,}"). Nothing was erased."; exit 1; }
. tools/env.sh
case $(../../home/tinydeck-home/tools/which.sh "$PORT") in cardputer) IS=core1;; cyd-s3) IS=core2;; *) IS="neither core";; esac
[ "$IS" = "$CORE" ] || { echo "The board on $PORT is $IS, not $CORE. Nothing was erased."; exit 1; }
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
esp() { python -m esptool --chip esp32s3 -p "$PORT" -b 921600 --after no_reset "$@"; }
MAC=$(esp read_mac 2>/dev/null | sed -n 's/^MAC: *//p' | head -1 | tr -d ':')
# only beside this very Tandem, running from its first slot: anything else may be what runs
esp verify_flash 0x8000 "$IMAGES"/partition_table/partition-table.bin 0x10000 "$IMAGES"/$BIN > "$T/verify" 2>&1 ||
    { echo "This core doesn't have the Tandem in $IMAGES. Run tools/install.sh $CORE first. Nothing was erased."; exit 1; }
esp read_flash 0x9000 0x7000 "$T/both" >/dev/null
head -c $((0x5000)) "$T/both" > "$T/nvs"
tail -c $((0x2000)) "$T/both" > "$T/ota"
[ "$(python tools/clean.py slot "$T/ota")" = 0 ] || { echo "It may be running from its second slot. Run tools/install.sh $CORE first. Nothing was erased."; exit 1; }
read -r AT SIZE < <(python tools/clean.py spans $CORE "$IMAGES"/$BIN)
echo "$CORE, $MAC, on $PORT. This erases, for good:"
echo "  $((SIZE / 1024)) KB beside Tandem, where the old programs were"
OLD=$(python tools/clean.py list "$T/nvs" $CORE)
[ -z "$OLD" ] || { echo "and these old settings:"; echo "$OLD"; }
[ "$OK" = yes ] || read -rp "Type yes to go on: " OK
[ "$OK" = yes ] || { echo "Nothing was erased."; exit 1; }
if [ -n "$OLD" ]; then
    mkdir -p backup
    cp "$T/nvs" "backup/$CORE-$MAC-$(date +%Y%m%d-%H%M%S)-settings.bin"
    python tools/clean.py nvs "$T/nvs" "$T/new" $CORE
    esp write_flash 0x9000 "$T/new" >/dev/null
fi
esp erase_region "$AT" "$SIZE" >/dev/null
esp verify_flash 0x10000 "$IMAGES"/$BIN >/dev/null || { echo "Tandem itself isn't right any more: run tools/install.sh $CORE."; exit 1; }
python -m esptool --chip esp32s3 -p "$PORT" --after hard_reset read_mac >/dev/null
echo "Done."
