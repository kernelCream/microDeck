#!/bin/bash
# Puts a core back exactly as it was before tools/install.sh:   tools/restore.sh backup/core1-....bin [port]
set -e
F=$(realpath "$1"); PORT=${2:-/dev/ttyACM0}
cd "$(dirname "$0")/.."
. tools/env.sh
MAC=$(python -m esptool -p "$PORT" read_mac 2>/dev/null | sed -n 's/^MAC: *//p' | head -1 | tr -d ':')
case $(basename "$F") in *-"$MAC"-*) ;; *) echo "That backup isn't from the board on $PORT ($MAC). Nothing was written."; exit 1;; esac
read -rp "Write $(basename "$F") back to $MAC? Type yes: " OK
[ "$OK" = yes ] || { echo "Nothing was written."; exit 1; }
python -m esptool --chip esp32s3 -p "$PORT" -b 921600 --after hard_reset write_flash 0 "$F"
