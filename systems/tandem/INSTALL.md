# Tandem on your microDeck: a guide for you and your Claude

This gets the same system, with the same apps, onto another microDeck. If you use Claude Code, open it in this folder
(`systems/tandem`) and say: **"Follow INSTALL.md and install Tandem on my deck."** Claude does the typing; you plug in the cables.

## What you need

| | |
|---|---|
| Core 1 (bottom) | M5Stack **Cardputer ADV** (ESP32-S3, 8 MB flash) |
| Core 2 (top) | **CYD-S3**: Hosyond 2.8" ESP32-S3 with capacitive touch, 16 MB flash, 8 MB PSRAM. The older CYD and the CYD-C5 can't run Tandem |
| The wires between them | as for microDeck Home: the main [README](../../README.md) and [S3.md](../../home/tinydeck-home/cyd/S3.md) |
| SD card | in Core 1, FAT32. Tandem starts without one; Maps and Academy need it |
| A computer | Linux. The scripts were only ever run there; for others see "By hand" below |
| A USB cable that carries data | many only charge |

## 1. Set the computer up

```sh
sudo apt install git curl unzip python3-venv      # Debian, Ubuntu; elsewhere the same things by their names there
git clone https://github.com/kernelCream/microDeck.git
cd microDeck
python3 -m venv esp32/tools/venv
esp32/tools/venv/bin/pip install esptool==5.6.0 pyserial==3.5
sudo usermod -aG dialout $USER      # the serial port without sudo; then log out and in
```

That's all it takes to install. ESP-IDF is only needed to change Tandem (step 6).

## 2. Get the firmware

A build is never the same twice, byte for byte (the date is in it). To have **exactly** what the other decks run, take the ready-made images
from the newest `tandem-...` release: https://github.com/kernelCream/microDeck/releases

```sh
cd systems/tandem
mkdir -p release && cd release
curl -LO https://github.com/kernelCream/microDeck/releases/download/tandem-2026.12.31/tandem-2026.12.31.zip
unzip tandem-2026.12.31.zip && cd ..
```

`install.sh` checks the files against their `SHA256SUMS` before it writes anything.

## 3. Install it, one core at a time

Both boards show up as `/dev/ttyACM0`. Plug in **one**, not both.

```sh
tools/install.sh core1 --from release/tandem-2026.12.31      # Core 1 plugged in
tools/install.sh core2 --from release/tandem-2026.12.31      # then Core 2 instead
```

For each core it makes sure that the right board is connected, **saves the board's whole flash to `backup/`** (a few minutes), asks, writes, and
checks what it wrote. Another port: name it after the core, `tools/install.sh core1 /dev/ttyACM1 --from ...`.

- It replaces microDeck Home and the apps installed in the board's flash. The SD card isn't touched.
- Keep the backups: `tools/restore.sh backup/core1-....bin` puts a core back exactly as it was. They hold your Wi-Fi passwords, so never share
  or commit them (git ignores them).
- Both cores need Tandem, and the same version of it. With one done, the other just says it's waiting.
- "In use": another program has the port, often a serial monitor or the Claude Buddy service. Close that one first.
- No port at all: another cable, or hold the board's BOOT button (G0 on the Cardputer) while plugging it in.

## 4. The first start

Put the deck together and switch it on. The tour explains the keys. Then:

1. **Settings, Wi-Fi**: your network. **Settings, Date and time**: your time zone.
2. **Settings, Screens, "Steady the picture"**: slide until the stripes stand still, then Keep it. Every panel needs its own value; without
   this the top screen can show faint upright lines.
3. `dmesg` in the Terminal says "core1: the link is up" when the two cores hear each other.

## 5. What you have to get yourself

All 16 apps are in the firmware: Terminal, Files, Editor, Network, Packets, Maps, Academy, MicroAI, GPS, Groove, Rally, Level, X-Ray, Monitor, Settings,
Help. These need something more, which isn't in git because of its size or because it's personal:

| For | What | How |
|---|---|---|
| Maps | a pack for each city, in the card's `maps` folder | `esp32/tools/venv/bin/pip install osmium==4.3.2 shapely==2.2.0 numpy pillow requests`, then in `apps/tinydeck-maps`: `../../esp32/tools/venv/bin/python tools/mkmap.py --list`, and the same with a name from the list. Copy the folders it makes in `release/sdcard/maps` |
| Academy | the course pack, 1.9 GB, as `academy` at the top of the card | the easy way: get the folder from somebody who has it. Making it takes 11 GB and hours: [its README](../../apps/tinydeck-academy/README.md). Copy it with the card in the computer, never over USB |
| MicroAI | your own free Gemini key | https://aistudio.google.com; the app asks for it. Never commit it |
| GPS, Maps following you | a GPS module on Core 1's Grove port | optional |

## 6. Building it yourself

Needed to change anything. ESP-IDF **v5.5.2**, this version:

```sh
mkdir -p ~/esp && git clone -b v5.5.2 --recursive https://github.com/espressif/esp-idf ~/esp/esp-idf
~/esp/esp-idf/install.sh esp32s3
cd systems/tandem
cardputer/build.sh ; cyd/build.sh                # Core 1, Core 2
tools/host/tests.sh                              # needs g++ and make; without a city pack (step 5) one Maps check fails: "no pack to draw"
tools/install.sh core1 ; tools/install.sh core2  # without --from: what was just built
```

MicroPython and libssh2 are in `third_party`: nothing else is downloaded. The window simulator (`tools/host/build/sim`) needs `libx11-dev`.

## Updating later

Pull, get the newest release, and run step 3 with `--no-backup`. Files and settings on the deck stay. Always update both cores.

## By hand, without the scripts (Windows, macOS)

**Make a backup first**, and be sure which board it is: `esptool --port PORT read-mac` says "Embedded Flash 8MB" for Core 1 and "Embedded PSRAM 8MB"
for Core 2. The wrong image on a board doesn't break it for good, but it won't start. PORT is like `COM5` or `/dev/cu.usbmodem1101`.

```sh
esptool --port PORT --baud 921600 read-flash 0 0x800000 core1-backup.bin        # Core 2: 0x1000000
cd tandem-2026.12.31/core1                                                      # or core2
esptool --chip esp32s3 --port PORT --baud 921600 write-flash "@flash_args"
```

This way hasn't been tried on Windows or macOS yet. If you do, write down here what was needed.
