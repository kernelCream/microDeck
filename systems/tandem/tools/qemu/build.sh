#!/bin/bash
# Both firmwares for Espressif's emulator (build-qemu/flash.bin), and the PC's Core 1, which has a card and keys.
set -e
cd "$(dirname "$0")"
. "${IDF_PATH:-$HOME/esp/esp-idf}/export.sh" >/dev/null 2>&1
export TANDEM_QEMU=1
B=../../cyd/build-qemu
mkdir -p $B ../../cardputer/build-qemu
rm -f $B/sdkconfig ../../cardputer/build-qemu/sdkconfig
idf.py -C ../../cyd -B $B -D SDKCONFIG="$PWD/$B/sdkconfig" -D SDKCONFIG_DEFAULTS="$PWD/../../cyd/sdkconfig.defaults;$PWD/sdkconfig.qemu" build
(cd $B && python -m esptool --chip esp32s3 merge_bin -o flash.bin --fill-flash-size 16MB @flash_args)
idf.py -C ../../cardputer -B ../../cardputer/build-qemu -D SDKCONFIG="$PWD/../../cardputer/build-qemu/sdkconfig" -D SDKCONFIG_DEFAULTS="$PWD/../../cardputer/sdkconfig.defaults;$PWD/sdkconfig.qemu1" build
(cd ../../cardputer/build-qemu && python -m esptool --chip esp32s3 merge_bin -o flash.bin --fill-flash-size 8MB @flash_args)
g++ -std=c++17 -O1 -g -fno-exceptions -DTANDEM_HOST -I../../os/kernel -I../../os/ui -I../../shared -I../host core1d.cpp ../host/core1_host.cpp ../../shared/io_service.cpp -o $B/core1d -lpthread
