# microDeck

**microDeck** is a two-screen pocket computer: **two cores working together**, each an ESP32-S3 with its
own screen, linked by a 5 Mbaud serial line.

| | **Core 1** (bottom) | **Core 2** (top) |
|---|---|---|
| Board | M5Stack **Cardputer ADV** | Hosyond **CYD-S3** 2.8" IPS ("ES3C28P") |
| Chip | ESP32-S3, 8 MB flash, no PSRAM | ESP32-S3, 16 MB flash, 8 MB PSRAM |
| Screen | 240x135, 1.14" | 320x240, 2.8", capacitive touch |
| Does | keyboard, speaker, microSD, battery, Wi-Fi + BLE, IR, the logic | the big picture, touch, a second Wi-Fi radio |

Every program is written in two halves: Core 1 usually handles input, sound, files, the network and the
logic, and Core 2 draws the big picture and handles touch. Users only ever see "Core 1" and "Core 2";
the code and the folders still use the boards' names (`cardputer/` = Core 1, `cyd/` = Core 2, and the
older name **TinyDeck** in paths such as `home/tinydeck-home`).

**microDeck Home** is the operating system on both cores: a launcher with a dock, settings, Wi-Fi,
Bluetooth, IR, SSH, a level, system tools and weather. From the card it starts **SD apps** (games,
a planetarium, a word processor, offline Wikipedia, maps, a Game Boy emulator…), installing each
half onto its core. Hold **G0** for 2 s in any app to go back to Home.

This repository has the source, build scripts and PC test tools. It does not
include build output, toolchains, flash backups, large data packs or game ROMs. **What you need to
download** below lists all of them and where to get them, and **[NOT-IN-GIT.md](NOT-IN-GIT.md)** says
what is left out, which of it is already on the deck's SD card, and what a new PC needs to start.

---

## Contents

- [Architecture: Core 1 and Core 2](#architecture-core-1-and-core-2)
- [Hardware](#hardware)
- [What you need to download](#what-you-need-to-download)
- [Setting up the build machine](#setting-up-the-build-machine)
- [Building and flashing](#building-and-flashing)
- [The SD card](#the-sd-card)
- [How it works](#how-it-works)
- [Repository layout](#repository-layout)
- [Apps](#apps)
- [Testing on the PC](#testing-on-the-pc)
- [Not in this repository](#not-in-this-repository)
- [Third-party code](#third-party-code)

---

## Architecture: Core 1 and Core 2

```
          Core 2  (CYD-S3, top)                          Core 1  (Cardputer ADV, bottom)
 ┌──────────────────────────────────┐            ┌──────────────────────────────────┐
 │ microDeck Home (cyd/, PlatformIO)│            │ microDeck Home (cardputer/, IDF) │
 │  draws its own view of each page │  UART link │  pages, keyboard, sound, SD card │
 │  touch → events                  │◄──────────►│  Wi-Fi/BLE, IR, SSH, the logic   │
 │  2nd Wi-Fi radio                 │  5 Mbaud   │  installs SD apps on both cores  │
 │  PSRAM: whole frames, app images │ (apps too) │                                  │
 │  slots: maps notes app0..app2    │            │  slots: maps notes sd            │
 └──────────────────────────────────┘            └──────────────────────────────────┘
```

- **The link.** Core 1's G3/G4 to Core 2's UART connector. Home starts at 2 Mbaud and moves to
  **5 Mbaud** once Core 2 says it is a CYD-S3 (`L_BAUD`); it falls back to 2 Mbaud if frames don't hold.
  **Apps run at 5 Mbaud too**: as Home starts an app it writes which top screen it saw (NVS `tdk`/`cydkind`,
  2 = CYD-S3), the app's Core 1 half reads it with `tdk_link_baud()` and its Core 2 half uses
  `cyds3::LINK_BAUD`. Frames: `A5 <protocol> | type | len (LE16) | payload | CRC16-CCITT` (table CRC).
- **No pixels cross the link in Home.** Core 1 sends small state messages (the page, the selection,
  status, readings) and Core 2 draws its own, richer view. Most pages are re-sent 5 times a second;
  live readings (the Level) go every frame (`Page::sync_every()`).
- **Installing an app** (`cardputer/main/sdapps.cpp`, Core 2's side in `cyd/src/main.cpp`):
  1. Core 1 asks Core 2 whether it already holds the app's half (an image is known by the SHA-256 it
     carries at its end, so nothing is read through first). If so, nothing crosses.
  2. Otherwise Core 1 **streams** the half at the link's full speed into Core 2's PSRAM, up to 32 KB ahead
     of what Core 2 has confirmed; a gap is asked for again (measured: ~350 KB/s, no resends).
  3. Then **both cores write their flash at once**, a 64 KB block at a time, skipping any block that
     already holds the right bytes, and check the image as the bootloader will.
  4. Both set their boot partition and restart into the app.
  Flash writes stop a chip for a moment, so they only happen between frames: no torn screens.
  A typical app installs in 3–4 s; an app already in its slots starts at once.
- **The install screens** (`shared/view_install.h`): a dial for each core on its own screen, and while
  Core 2's half is on its way the data is seen leaving Core 1's screen and arriving in Core 2's, lined
  up across the real gap between the screens (the fit set in Rollaway).
- **Home's Level** (Settings → Level) is the version from the laptop: Core 1 sends the reading every frame and
  Core 2 draws it as it arrives. The desktop's pitch gliding and pitch sign flip were not kept.

### Rules for every app (whichever machine builds it)

The same infrastructure on every build machine. Before calling a port done, check each point:

1. **Two halves, two names.** `cardputer/` is Core 1's half (ESP-IDF 5.5.2), `cyd/` is Core 2's
   (PlatformIO `env:cyd-s3`, or ESP-IDF `./build.sh s3` → `build_s3/`), `shared/` holds the protocol and the code
   both use. Anything a user sees says **Core 1** (bottom) and **Core 2** (top), and **microDeck**: never
   "Cardputer", "CYD" or "TinyDeck". Code, logs and folder names may keep the old names.
2. **The link at 5 Mbaud.** Core 1: `cfg.baud_rate = tdk_link_baud();` from `tdk_return.h` (5 Mbaud when Home
   saw a CYD-S3, 2 Mbaud for the classic CYD). Core 2: `s3link.begin(Serial, cyds3::LINK_BAUD, rxbuf)` and,
   while nothing has been heard, `s3link.try_other(Serial, cyds3::LINK_BAUD)` (Arduino,
   `boards/cyd_s3_board.h`), or `cyds3::link_pins/link_heard/link_try_other/link_baud` (ESP-IDF,
   `boards/cyd_s3_idf.h`). Both try the wires the other way round, then 2 Mbaud, so an old half still links.
3. **`tdk_return.h`.** Every Core 1 half carries a copy of `home/tinydeck-home/shared/tdk_return.h` (hold G0 2 s →
   both cores go home; the link speed). Copy the newest one in when it changes; a few apps add a hook
   (Notes/Maps/MicroAI/MicroKnowledge `tdk_before_home`, Writer/Wiki/Academy `tdk_home_req`), keep those lines.
   Every app calls `esp_ota_mark_app_valid_cancel_rollback()` at startup.
4. **Core 2's screen.** Use `cyds3::begin()` / `cyds3::landscape()` (or `cyd_s3_idf.cpp` under the same `lcd::`
   calls): the IPS panel's VCOM, colours inverted, turned 180 when Home holds the deck that way. Whole frames
   go out in step with the panel's refresh (`cyds3::measure_refresh` + `send_turned` / `Pusher`; built into
   `cyd_s3_idf.cpp`): no tearing. Keep Core 2 snappy.
5. **Touch.** Everything on Core 2 works with a finger: large targets, no calibration on the S3.
6. **Look.** Clean Apple/Google style, grayscale until selected, no rings or pills.
7. **Install path.** `home/tinydeck-home/tools/sdapps.py` packs `cardputer.bin`, `cyd-s3.bin` (the `S3` table) and
   `info.txt`; `tools/push.py release/sdcard` sends them to the card over USB while Home runs. Home installs
   them with the streamed install above. Never flash an app over Home's `factory` slot.
8. **Test on the PC first** (`tools/host`), then on the deck. Run `tools/which.sh` before every flash: both cores
   are ESP32-S3s on `/dev/ttyACM*`.

---

## Hardware

| Part | Notes |
|---|---|
| **Core 1: M5Stack Cardputer ADV** | ESP32-S3, 8 MB flash, no PSRAM. Its stock 1750 mAh battery powers both boards. The original (non-ADV) Cardputer is not supported: the keyboard, codec and pins differ. |
| **Core 2: CYD-S3** (Hosyond ESP32-S3 2.8" IPS, "ES3C28P") | The top screen since 2026-12-11: ILI9341V IPS + FT6336G capacitive touch, 16 MB flash, 8 MB PSRAM. Pins, panel values and USB test commands in `home/tinydeck-home/cyd/S3.md`. Its UART connector goes to the Cardputer's G3/G4 either way round (Home finds the order). |
| **CYD, ESP32-2432S028** ("Cheap Yellow Display"), the earlier top screen | 2.8" 320x240 ILI9341 + XPT2046 resistive touch, ESP32, 4 MB flash. Get the **ILI9341** version; the "2USB" ST7789 variants need display changes. |
| A 4-wire cable | From the CYD's **P1** connector (JST 1.25 mm, 4 pin) to the Cardputer's **EXT** header. |
| microSD card | FAT32. 4 GB is enough without the Wikipedia data, 2 GB+ more with it. |
| A case (optional) | Anything that holds the CYD above the Cardputer. The 3D-printed case files are not published here. |

### Wiring

| CYD P1 | Cardputer ADV EXT |
|---|---|
| VIN (5V) | 5V OUT |
| GND | GND |
| TXD | **G4** (Cardputer RX) |
| RXD | **G3** (Cardputer TX) |

The CYD's UART0 is also its USB-serial port (CH340). So:

- **Flash the CYD with the Cardputer unplugged from it, or at least switched off.** The two boards share
  5 V, and the Cardputer would talk on the same RX line.
- The Cardputer shows up as `/dev/ttyACM0` (native USB), the CYD as `/dev/ttyUSB0`.
- **Core 2 (the CYD-S3) is also an ESP32-S3 on `/dev/ttyACM0`.** Run `home/tinydeck-home/tools/which.sh` before
  every flash: it says `cardputer` or `cyd-s3`. Writing one's image into the other blanks its screen.
- **Where the screens sit** (for the apps that roll a ball from one to the other, Rollaway and Pinball):
  the Cardputer screen's centre is **6.5 mm left** of the top screen's, **20.0 mm** below its lower edge,
  as fitted by eye in Rollaway (G). Kept in NVS `rollaway`/`set`; Pinball reads it.

---

## What you need to download

Nothing here is bundled. Install or fetch these yourself.

### Required

| What | Version | Where | Used for |
|---|---|---|---|
| Linux | tested on Linux Mint 22 / Ubuntu 24.04 | | the build scripts are bash |
| **ESP-IDF** | **v5.5.2** | https://github.com/espressif/esp-idf (install to `~/esp/esp-idf`, or set `$IDF_PATH`) | every Cardputer firmware and most CYD halves |
| **PlatformIO Core** | 6.2 (platform `espressif32@^6.9.0` downloads itself) | `pip install platformio`, or https://platformio.org/install/cli | Home's CYD side and the Arduino-based CYD halves |
| Python | 3.10+ | | the tools; packages in `requirements.txt` |
| gcc / g++, make | | your distro (`build-essential`) | the PC previews and tests |

The ESP-IDF projects pull their component-manager dependencies themselves on the first build
(`managed_components/`). The PlatformIO ones fetch `lovyan03/LovyanGFX@1.2.7`, and for Etsy also
`M5Unified`, `M5GFX` and `ArduinoJson`.

### Only for some parts

| What | Where | Needed for |
|---|---|---|
| **MicroPython v1.29.0** | `git clone --depth 1 -b v1.29.0 https://github.com/micropython/micropython esp32/tools/micropython`, then `git -C esp32/tools/micropython apply ../micropython-v1.29.0.patch` | SnakeByte OS (the Python-learning OS built into Home's flash) |
| Simple English Wikipedia dump | https://dumps.wikimedia.org/simplewiki/latest/ → `simplewiki-latest-pages-articles.xml.bz2` | the Wiki and Ask apps' data (`apps/tinydeck-wiki/tools/mkwiki.py`) |
| OpenStreetMap extracts | downloaded automatically from Geofabrik by `apps/tinydeck-maps/tools/mkmap.py` into `data/osm/` | the Maps app's city packs |
| Game Boy / Color ROMs | **your own cartridges' dumps** | GBDuo and GBDuo 2. None are included. |
| Test ROMs (free) | [gb-test-roms](https://github.com/retrio/gb-test-roms) (cpu_instrs), [dmg-acid2](https://github.com/mattcurrie/dmg-acid2), [cgb-acid2](https://github.com/mattcurrie/cgb-acid2), [libbet](https://github.com/pinobatch/libbet), [µCity](https://github.com/AntonioND/ucity), [240p test suite](https://github.com/pinobatch/240p-test-mini). Put them in `data/gbroms/` | `systems/gbduo2/build.sh test` |
| pokecrystal symbols | `pokecrystal11.sym` from the `symbols` branch of https://github.com/pret/pokecrystal, plus `data/maps/maps.asm` from its master branch | only to draw Pokémon Crystal's maps from **your own ROM** (`systems/gbduo2/tools/crystal/mkmaps.py`) |
| Kiwix Wikibooks ZIM + Wikibooks SQL tables + MathJax | see `apps/tinydeck-academy/README.md` | the Academy app's course pack (several GB, copied to the card from the PC) |
| An Etsy developer app | https://www.etsy.com/developers (your own keystring and secret; `apps/tinydeck-etsy/cardputer/tools/etsy_setup.py` logs in) | the Etsy app |

---

## Setting up the build machine

```sh
# 1. this repository (the scripts work from any path; the docs assume this one)
git clone <this repo> ~/Documents/microDeck
cd ~/Documents/microDeck

# 2. ESP-IDF v5.5.2
mkdir -p ~/esp && git clone -b v5.5.2 --recursive https://github.com/espressif/esp-idf ~/esp/esp-idf
~/esp/esp-idf/install.sh esp32,esp32s3,esp32c5

# 3. Python tools (esptool, pyserial, Pillow, PlatformIO, …)
python3 -m venv esp32/tools/venv
esp32/tools/venv/bin/pip install -r requirements.txt
export PATH="$PWD/esp32/tools/venv/bin:$PATH"     # for pio and esptool

# 4. serial ports without sudo
sudo usermod -aG dialout $USER                      # then log out and in
```

---

## Building and flashing

Each ESP-IDF project has a `build.sh` that sources ESP-IDF (`$IDF_PATH`, or `~/esp/esp-idf`) and
runs `idf.py build`. Each PlatformIO project builds with `pio run` in its folder.

### 1. microDeck Home on Core 1 (the Cardputer)

```sh
home/tinydeck-home/cardputer/build.sh
```

Then either write just Home (first install, or any update):

```sh
cd home/tinydeck-home/cardputer
. ~/esp/esp-idf/export.sh
idf.py -p /dev/ttyACM0 flash          # bootloader + partition table + Home
```

or build the full 8 MB image with the built-in firmwares (step 3) and flash that.

To put the Cardputer into download mode, hold **G0** while plugging in USB. Home only needs this
the first time.

### 2. microDeck Home on Core 2 (the CYD)

Unplug the CYD from the Cardputer and connect it to the PC on its own.

```sh
cd home/tinydeck-home/cyd
pio run -t upload --upload-port /dev/ttyUSB0
```

Touch needs a calibration, which **TinyDeck Groove** makes and Home reuses (same CYD, NVS
namespace `groove`). Start Groove from Home once and tap the three targets. Hold the CYD's BOOT
button at power-on in Groove to redo it. Until then, Home's CYD screen works but ignores touch.

**Core 2, the CYD-S3** (the top screen now) is an ESP32-S3 on its own USB, also `/dev/ttyACM0`: check
with `home/tinydeck-home/tools/which.sh` first (it must say `cyd-s3`). The first time, erase `otadata`
(0xe000) so it boots Home:

```sh
cd home/tinydeck-home/cyd
pio run -e cyd-s3 -t upload --upload-port /dev/ttyACM0
# later updates, Home only:
pio run -e cyd-s3 && python -m esptool --chip esp32s3 -p /dev/ttyACM0 write_flash 0x10000 .pio/build/cyd-s3/firmware.bin
```

Core 2 is powered by Core 1 through the link, so with Core 1 on USB both run; to flash Core 2, plug its
own USB in with Core 1 unplugged.

Touch is capacitive and needs no calibration. The apps' top halves for it are `cyd-s3.bin` (env `cyd-s3`
in each app's `cyd/`, or `cyd/build.sh s3` for Code).

### 3. The full images (optional: Home plus the built-in firmwares)

> Since 2026-12-11 Flight, Groove and SnakeByte are SD apps like the rest (their Cardputer images are
> `home/tinydeck-home/release/builtin/*.bin`, see NOT-IN-GIT.md), and Home's Cardputer flash has the
> slots in the table under *Flash layout*. The steps below are for the older layout.

Home's Cardputer flash has fixed slots for three firmwares that are not on the card: **SnakeByte**
(MicroPython), **Groove** and **Flight**. Build them, then compose one image per chip:

```sh
apps/tinydeck-groove/cardputer/build.sh
apps/tinydeck-flight/cardputer/build.sh
esp32/tools/build_firmware.sh                # SnakeByte; needs the MicroPython clone above
(cd home/tinydeck-home/cyd && pio run)
python3 home/tinydeck-home/tools/compose.py  # → home/tinydeck-home/release/TinyDeck-{Cardputer,CYD}-full.bin
```

`compose.py` also needs `home/tinydeck-home/release/snakebyte-vfs-512k.img`, SnakeByte's small
LittleFS partition (`main.py`, `boot.py`). `build_firmware.sh` makes the files in `esp32/build-fw/fs/`.
Pack them at 512 KB with the MicroPython unix port, the same way that script does:
`micropython -X heapsize=24M esp32/tools/mkfsimg.py esp32/build-fw/fs <out.img> 0x80000`.

Flash the images. This leaves the NVS area alone, so settings and touch calibration survive:

```sh
home/tinydeck-home/tools/flash.sh cardputer        # or cardputer-home / cardputer-apps / cardputer-layout
home/tinydeck-home/tools/flash.sh cyd              # CYD alone on USB
```

### 4. SD apps

Each app in `apps/` (and `systems/dark116`, `systems/gbduo2`) builds to a `cardputer.bin` and a `cyd.bin`:

```sh
apps/tinydeck-rally/cardputer/build.sh             # ESP-IDF side
(cd apps/tinydeck-rally/cyd && pio run)            # PlatformIO side (others have cyd/build.sh)
```

Then lay out the card's files:

```sh
python3 home/tinydeck-home/tools/sdapps.py         # every app it lists → home/tinydeck-home/release/sdcard/
apps/tinydeck-curbside/tools/pack.sh               # these four pack themselves into their release/sdcard/
apps/tinydeck-maps/tools/pack.sh
apps/tinydeck-notes/tools/pack.sh
systems/gbduo2/tools/pack.sh
```

`sdapps.py` also copies the CYD halves of the built-in firmwares (`flight`, `groove`, and
`mirror` = `systems/cyd-mirror` env `cyd-p1`) to `tinydeck/cyd/`. Build those first.

---

## The SD card

FAT32. Copy the `release/sdcard/` trees onto it, or send them over USB while Home is on its home
screen, without taking the card out:

```sh
python3 home/tinydeck-home/tools/push.py home/tinydeck-home/release/sdcard /dev/ttyACM0
```

```
/tinydeck/apps/<Name>/cardputer.bin   an SD app: the Cardputer half
                    /cyd-s3.bin      the CYD-S3 half (the apps ported to it)
                    /cyd.bin         the classic CYD half (optional)
                    /info.txt        name=… tagline=…
/tinydeck/cyd/flight.bin             CYD halves of the built-in firmwares
             /groove.bin
             /mirror.bin
/gbduo/roms/                         your .gb / .gbc files (GBDuo 2)
/gbduo/saves/                        battery saves and save states (made by GBDuo 2)
/gbduo/guides/                       guides and memory watches (systems/gbduo2/sdcard/gbduo/guides)
/wiki/simple/                        the Wiki data (mkwiki.py output)
/maps/<City>/                        Maps packs (mkmap.py output)
/notes/  /code/  /Documents/         files the Notes, Code and Writer apps keep
```

---

## How it works

### Two chips, one device

- **The link.** Cardputer G3/G4 ↔ the CYD's UART0, at 5,000,000 baud with the CYD-S3 (Home and apps),
  2,000,000 with the classic CYD; see *Architecture* above. Frames are
  `A5 <protocol> | type | len (LE16) | payload | CRC16-CCITT`. Each program has its own protocol
  byte, so a firmware ignores frames meant for another. Home's protocol is in
  `home/tinydeck-home/shared/link.h`.
- **No pixels cross the link in Home.** The Cardputer sends small state messages (the page, the
  selection, status, weather) and the CYD draws its own, richer view of the same page. Its touches go
  back as events. The CYD also lends its radios: a second Wi-Fi for scanning, and Classic Bluetooth,
  which the S3 lacks.
- **Games split the work the same way.** For example, Rally runs 500 Hz car physics and sound on
  the Cardputer and the 3D stage on the CYD; Suncoast runs the city on both and a voxel renderer
  on the CYD. GBDuo 2 runs the same Game Boy on both chips in lockstep, with only the buttons crossing.
- **Drawing on the CYD.** The ESP32 has no PSRAM and too little RAM for a 320x240 frame buffer, so
  the CYD halves draw the screen in horizontal bands (usually 16), sent to the panel by DMA. The 3D
  games render bands on both cores. A slow per-frame draw shows as tearing, so the renderers are
  built to finish each band quickly.
- **Sound** comes from the Cardputer's ES8311 codec and speaker (I2S), never from the CYD.
- **Saves and files** live on the Cardputer's microSD card. Apps that need data on the CYD (GBDuo 2's
  cartridge) copy it across the link into the CYD's flash.

### Flash layout and app switching

Since 2026-12-11 (`home/tinydeck-home/cardputer/partitions.csv`, `cyd/partitions_s3.csv`):

| Core 1: Cardputer (8 MB) | | Core 2: CYD-S3 (16 MB) | |
|---|---|---|---|
| `factory` 0x010000 (2 MB) | microDeck Home | `factory` 0x010000 (2 MB) | microDeck Home (top screen) |
| `maps` 0x210000, `notes` 0x2D0000 (768 KB each) | Maps and Notes, kept installed | `maps` 0x210000, `notes` 0x310000 (1 MB each) | their top halves |
| `sd` 0x390000 (3.3 MB) | the current SD app | `app0`..`app2` 0x410000.. (2 MB each) | the last three apps' top halves (a cache: the one used longest ago makes way) |
| `vfs`, `rootfs`, `ghosts` | SnakeByte files, dark116's root filesystem, Rally's ghost laps | `gbcart` 0xA10000, `storage` 0xE10000 | GBDuo 2's cartridges, LittleFS |

The classic CYD (4 MB) keeps `factory` + one `sd` slot + `gbcart`.

Starting an SD app (details under *Architecture*):

1. Home streams Core 2's half (`cyd-s3.bin`) into Core 2's PSRAM, unless one of its slots holds it already.
2. Core 1 writes `cardputer.bin` into its slot while Core 2 writes its half into a slot of its cache.
   Each slot remembers which image it holds, so starting the same app again skips the copy.
3. Both cores set their boot partition and restart.

Going back to Home:

1. Holding G0 for 2 s makes the app send `!TDHOME!` down the link.
2. Both chips boot their `factory` slot again.
3. Home also sends `!TDHOME!` at boot, so a CYD left in an app follows it.

The bootloaders have app rollback enabled. **Every app must call
`esp_ota_mark_app_valid_cancel_rollback()` at startup**, or the next reset rolls back to Home.

### Settings

Home's settings live in NVS (namespace `tdhome`). The full-image flash script skips NVS, so
reflashing keeps Wi-Fi networks, brightness, the time zone, the battery calibration and the
CYD's touch calibration.

---

## Repository layout

| Folder | What it is |
|---|---|
| `home/tinydeck-home/cyd-c5` | TinyDeck Home's CYD side for the **CYD-C5** (NiceMCU-C5 2.8" IPS, ESP32-C5), the classic CYD's replacement: same sources as `cyd/`, built with ESP-IDF. Wiring, measurements and the architecture plan in its README. |
| `home/tinydeck-home` | **microDeck Home**. `cardputer/` (Core 1, ESP-IDF), `cyd/` (Core 2, PlatformIO), `shared/` (link protocol, views, fonts, icons both use), `tools/` (`compose.py`, `flash.sh`, `sdapps.py`, `push.py`, PC screen previews in `tools/host`). |
| `apps/` | SD apps, each with `cardputer/`, `cyd/`, `shared/` (protocol + code both chips use), `tools/` (PC tests, data makers) and often a README. |
| `systems/dark116` | A Unix-like OS: bash-compatible shell, ~200 commands, the CYD as its 80x30 terminal. Runs as an SD app. |
| `systems/tandem` | **Tandem**: a Linux-like desktop of its own, in Home's place: windows, a bash shell, files, users, processes, one Wi-Fi for everything, nmap and packet capture, Python, ssh and scp, Maps, Academy, MicroAI, GPS, Groove, Rally, X-Ray. Core 2 is the computer, Core 1 its keyboard, card, sound and second screen. **To install it: [INSTALL.md](systems/tandem/INSTALL.md)**, which a Claude can follow. |
| `systems/gbduo2` | Game Boy / Color in lockstep on both chips (see its README). `systems/gbduo` is the first version (the game on the Cardputer, streamed to the CYD). |
| `rallyC5` | Test (paused): TinyDeck Rally alone on the NM-CYD-C5 (ESP32-C5, capacitive touch), with the board's pin map and C5 performance notes, for swapping the CYD for the C5. See its README. |
| `systems/cyd-mirror` | CYD firmware that acts as a second screen over the link (SnakeByte's CYD half). |
| `esp32/` | **SnakeByte OS**, the MicroPython learning OS (`firmware/pyos`, board definition in `firmware/board/CARDPUTER_ADV`), its PC simulator (`sim/`) and build/flash tools (`tools/`). |
| `requirements.txt` | Python packages for all the tools. |

---

## Apps

| App | Folder | |
|---|---|---|
| Suncoast | `apps/tinydeck-suncoast` | Open coastal city: voxel 3D on the CYD, minimap below; walk or take any car. |
| Rally | `apps/tinydeck-rally` | Rally racing: 500 Hz physics and sound below, the 3D stage on top. |
| MicroAI | `apps/tinydeck-microai` | Chat with Claude (Anthropic API) or a model on your network (Ollama): type below, the answer streams in, formatted, on top. |
| MicroKnowledge | `apps/tinydeck-knowledge` | An offline research station: encyclopedia (Wiki's pack), notes with `[[links]]`, courses, a reference library and spaced-repetition flash cards. Search everything below, read on top. |
| Academy | `apps/tinydeck-academy` | Free courses offline: every Wikibooks book (~3,000) with figures and formulas; catalogue below, the lesson on top. Needs its pack on the card. |
| Curbside | `apps/tinydeck-curbside` | Parking with real car physics: the lot from above on the CYD, the parking camera and dash below. |
| Clump | `apps/tinydeck-clump` | Roll things up into a growing clump. |
| Flight | `apps/tinydeck-flight` | Cessna 172 flight sim with instruments and missions (built into Home's flash). |
| Pinball | `apps/tinydeck-pinball` | "Nebula", a table across both screens: the ball drops through a gate straight above the Cardputer screen and crosses the real gap (Rollaway's method); CYD-S3 top half, touch flippers. |
| Rollaway | `apps/tinydeck-rollaway` | A marble that rolls from one screen onto the other at their real sizes and places; tilt, keys or touch. Fits the screens (G). |
| Tilt Worlds | `apps/tinydeck-tilt` | Marble labyrinth steered with the accelerometer. |
| Umbra | `apps/tinydeck-umbra` | Platformer: the Light world on one screen, the Shadow world on the other. |
| Keeper | `apps/tinydeck-keeper` | Lighthouse keeper with a voxel island. |
| Aquarium | `apps/tinydeck-aquarium` | A living aquarium scene. |
| Groove | `apps/tinydeck-groove` | Groovebox: sound on the S3, touch pads on the CYD (built into Home's flash). |
| GPS | `apps/tinydeck-gps` | Checks a GPS module on the Cardputer's Grove port (TX on G1 or G2; it finds the pin and baud itself): fix, satellites and signal, raw NMEA (Tab); a compass (GPS course + gyro, or a sun sight); local time, the sun, the trip; a sky plot of the satellites on the CYD-S3. |
| Sky | `apps/tinydeck-sky` | Planetarium (Astronomy Engine, d3-celestial data); the place and clock from a GPS module on the Grove port. |
| Code | `apps/tinydeck-code` | A small VS Code with Lua 5.4: side bar below, editor on top. |
| Writer | `apps/tinydeck-writer` | Word processor: .odt/.docx/.txt, PDF export. |
| Wiki / Ask | `apps/tinydeck-wiki` | Offline Wikipedia: search below, the article on top. Ask answers questions from it. |
| Notes | `apps/tinydeck-notes` | Quick notes and checklists (plain `.txt` in `/notes`). |
| Maps | `apps/tinydeck-maps` | Offline OpenStreetMap maps (a city or a whole state): vector map on the CYD, search below; GPS on the Grove port, hiking trails and camps with a trail card, hike stats and auto-start at trailheads. |
| Etsy | `apps/tinydeck-etsy` | Etsy shop monitor (needs your own Etsy API app). |
| dark116 | `systems/dark116` | The Unix-like OS. |
| GBDuo 2 | `systems/gbduo2` | Game Boy / Color, with guides, maps and live game values on the Cardputer. |

### Port status (2026-12-14)

The same on both build machines: what each app has on the microDeck (Core 2 = CYD-S3). **Core 2 half**: a
`cyd-s3.bin` in its SD folder (`S3` table in `home/tinydeck-home/tools/sdapps.py`); an app without one runs on Core 1
alone. **5 Mbaud**: the link at the CYD-S3's speed (rule 2 above). **In step**: whole frames sent in step with the
panel's refresh (rule 4); the others still push LovyanGFX bands as they are drawn.

| App | Core 2 half | Ported on | 5 Mbaud | In step | Core 2's build |
|---|---|---|---|---|---|
| Maps | yes: vector map, trails, camps, hike HUD, GPS | laptop, then desktop (trails, GPS) | yes | – | `cyd/` pio `cyd-s3` |
| Notes | touch list, note, editor | desktop | yes | – | pio `cyd-s3` |
| Etsy | touch views; taps reach Core 1 as its keys | desktop | yes | – | pio `cyd-s3` |
| MicroAI | New / Again / Stop, jump to the end, fling scrolling | desktop | yes | yes | pio `cyd-s3` |
| Keeper | whole frames, the state at 40 Hz | desktop | yes | yes | pio `cyd-s3` |
| Sky | its own touch UI: drag, pinch, tap to pick, Up now, Layers, Time; GPS fix and place | desktop | yes | – | `cyd/s3/`, pio `cyd-s3` |
| GPS | new, Core 2 only: the satellites' sky plot, compass | desktop | yes | – | pio `cyd-s3` |
| Suncoast | touch stick, ACT / RUN / HORN / CAM | desktop | yes | yes | IDF `./build.sh s3` |
| Academy | touch, no calibration | desktop | yes | yes | IDF `./build.sh s3` |
| Umbra | two fingers: hold a crate, tap to shoot or flip a lever | desktop | yes | yes | IDF `./build.sh s3` |
| GBDuo 2 | the game, in lockstep; cartridges in Home's flash | desktop | yes | yes | IDF `cyd/build.sh s3` |
| Rally | the 3D stage, touch | laptop | yes | – | pio `cyd-s3` |
| Flight | the 3D view and instruments | laptop | yes | – | pio `cyd-s3` |
| Groove | touch pads | laptop | yes | – | pio `cyd-s3` |
| Code | the editor, Lua's `scr.*` | laptop | yes | – | IDF `./build.sh s3` |
| Pinball | the upper table, touch flippers | laptop | yes | – | pio `cyd-s3` |
| Rollaway | the marble's top screen | laptop | yes | – | pio `cyd-s3` |
| Clump, Curbside, MicroKnowledge, Tilt, Wiki / Ask, Writer, Aquarium, dark116, SnakeByte | not yet: Core 1 only | | | | |

The ESP-IDF Core 2 halves (Suncoast, Academy, Umbra, Sky's older `cyd/main`) share
`home/tinydeck-home/boards/cyd_s3_idf.cpp`, which takes the place of `ili9341.cpp` under the same `lcd::` calls
(plus `cyds3::touch_*` and `link_*`). Sky is packed from `cyd/s3/` (PlatformIO), not from `cyd/build.sh s3`.

---

## Testing on the PC

Most projects have `tools/host/`. It compiles the drawing and game code for the PC with LovyanGFX
built as a library, so screens can be checked as images before flashing. For example:

```sh
home/tinydeck-home/tools/host/build_lgfx.sh                   # LovyanGFX for the PC, once
# the install screens on both cores, to scale, with a band-seam check and frame timing:
(cd home/tinydeck-home/tools/host && g++ -std=c++17 -O2 -w -DLGFX_LINUX_FB -DLGFX_USE_V1 \
   -I../../cardputer/components/LovyanGFX/src -I../../shared -o build/install_preview install_preview.cpp \
   build/liblgfx.a -lpthread && ./build/install_preview)
systems/gbduo2/build.sh test                                   # lockstep over a lossy link, CYD under QEMU
```

The PC programs write their pictures to `tools/host/out/`, which git ignores.

---

## Not in this repository

Kept out on purpose. Make them with the tools above, or bring your own:

- Build output (`build/`, `.pio/`, `managed_components/`) and all `.bin` images. Build them from source.
- Toolchains: ESP-IDF, PlatformIO packages, the Python venv, the MicroPython clone.
- Flash dumps and backups. They contain Wi-Fi passwords and other settings.
- `data/`: the Wikipedia dump and the Wiki packs made from it (~1 GB), OSM extracts, test ROMs, Academy's
  Wikibooks sources (~11 GB). The packs made from them are already on the deck's SD card: see NOT-IN-GIT.md.
- Game ROMs, saves, and anything drawn from a ROM (for example the Pokémon Crystal map pictures).
  `mkmaps.py` makes those from your own copy.
- Other people's projects kept for reference (NucleoOS: https://github.com/indecenti/NucleoOs).

---

## Third-party code

Bundled under their own licenses, kept next to the code:

- [LovyanGFX](https://github.com/lovyan03/LovyanGFX) (FreeBSD), in each `cardputer/components/LovyanGFX`.
- FatFs (ChaN) from ESP-IDF, in `components/fatfs`.
- [libssh2](https://github.com/libssh2/libssh2) (BSD), in Home.
- [esp_littlefs](https://github.com/joltwallet/esp_littlefs) / [littlefs](https://github.com/littlefs-project/littlefs) (BSD), in dark116.
- [Peanut-GB](https://github.com/deltabeard/Peanut-GB) and [minigb_apu](https://github.com/baines/MiniGBS) (MIT), Walnut-CGB (MIT), in the GBDuo cores.
- [Lua 5.4](https://www.lua.org) (MIT), in Code.
- [miniz](https://github.com/richgel999/miniz) (MIT) and [stb](https://github.com/nothings/stb) (public domain / MIT), in Writer and Wiki.
- [Astronomy Engine](https://github.com/cosinekitty/astronomy) (MIT) and [d3-celestial](https://github.com/ofrohn/d3-celestial) data (BSD), in Sky.
- [MicroPython](https://github.com/micropython/micropython) (MIT), downloaded separately for SnakeByte.

Map data © OpenStreetMap contributors (ODbL). Wikipedia text is CC BY-SA.
