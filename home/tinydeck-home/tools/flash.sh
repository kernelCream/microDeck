#!/bin/bash
# Writes a TinyDeck image to one chip, everything except the NVS area (settings, best times and the
# CYD's touch calibration survive).
#   tools/flash.sh cardputer [port]     (default /dev/ttyACM0)
#   tools/flash.sh cyd [port]           (default /dev/ttyUSB0; unplug the Cardputer first)
#   tools/flash.sh cardputer-apps       only the built-in firmware slots: SnakeByte, Groove, Flight (Home,
#                                       the sd slot and all data stay as they are)
#   tools/flash.sh cardputer-home       the partition table and Home (the slots, the sd one included, and
#                                       all data stay as they are)
#   tools/flash.sh cardputer-layout     the partition table and every app slot, Home included (for a new
#                                       layout; the data partitions - dark116's files, SnakeByte's, Rally's
#                                       ghosts - stay as they are, as do the settings)
set -e
cd "$(dirname "$0")/.."
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null
T=$(mktemp -d)
cut() { python3 -c "import sys; d=open(sys.argv[1],'rb').read(); open(sys.argv[4],'wb').write(d[int(sys.argv[2],16):int(sys.argv[3],16)])" "$@"; }
case "$1" in
    cardputer)
        IMG=release/TinyDeck-Cardputer-full.bin
        cut $IMG 0x0 0x9000 $T/a.bin
        cut $IMG 0xe000 0x800000 $T/b.bin
        python -m esptool --chip esp32s3 -p "${2:-/dev/ttyACM0}" -b 921600 write_flash 0x0 $T/a.bin 0xe000 $T/b.bin ;;
    cardputer-apps)
        IMG=release/TinyDeck-Cardputer-full.bin
        cut $IMG 0x440000 0x6e0000 $T/a.bin
        python -m esptool --chip esp32s3 -p "${2:-/dev/ttyACM0}" -b 921600 write_flash 0x440000 $T/a.bin ;;
    cardputer-home)
        IMG=release/TinyDeck-Cardputer-full.bin
        cut $IMG 0x8000 0x9000 $T/p.bin
        cut $IMG 0x10000 0x170000 $T/a.bin
        python -m esptool --chip esp32s3 -p "${2:-/dev/ttyACM0}" -b 921600 write_flash 0x8000 $T/p.bin 0x10000 $T/a.bin ;;
    cardputer-layout)
        IMG=release/TinyDeck-Cardputer-full.bin
        cut $IMG 0x8000 0x9000 $T/p.bin
        cut $IMG 0xe000 0x6e0000 $T/a.bin    # otadata (blank: boot Home) and every app
        python -m esptool --chip esp32s3 -p "${2:-/dev/ttyACM0}" -b 921600 write_flash 0x8000 $T/p.bin 0xe000 $T/a.bin ;;
    cyd)
        IMG=release/TinyDeck-CYD-full.bin
        cut $IMG 0x1000 0x9000 $T/a.bin
        cut $IMG 0xe000 0x400000 $T/b.bin
        python -m esptool --chip esp32 -p "${2:-/dev/ttyUSB0}" -b 921600 write_flash 0x1000 $T/a.bin 0xe000 $T/b.bin ;;
    *) echo "usage: $0 cardputer|cardputer-apps|cardputer-home|cardputer-layout|cyd [port]"; exit 1 ;;
esac
rm -rf "$T"
