# What's not in git, and where it is

This repository is **source only**. A fresh clone builds every firmware once the toolchains are
installed. It does not hold the big data the apps read (maps, Wikipedia, courses), and it doesn't
need to: **that data is already on the deck's SD card.** You only need it on a PC to *rebuild* a pack.

The sizes are from the build machine on 2026-12-12.

## To start working on a new PC

Only the toolchains (see the README's [Setting up the build machine](README.md#setting-up-the-build-machine)):

| What | Where it goes | Notes |
|---|---|---|
| ESP-IDF **v5.5.2** | `~/esp/esp-idf` (or set `$IDF_PATH`) | `install.sh esp32,esp32s3,esp32c5`: Cardputer and CYD-S3 are S3s, the classic CYD an ESP32, the CYD-C5 a C5 |
| PlatformIO Core | a venv, e.g. `~/.pio-venv` (the notes in this repo call `~/.pio-venv/bin/pio`) | the Arduino-based CYD halves (`pio run -e cyd-s3`); it fetches its platform and LovyanGFX itself |
| Python venv | `esp32/tools/venv` | `pip install -r requirements.txt` (esptool, pyserial, numpy, Pillow…). The tools call `esp32/tools/venv/bin/python` |
| LovyanGFX for the PC previews | `home/tinydeck-home/tools/host/build_lgfx.sh` | once; the `tools/host` previews link it |

That's enough to change, build, test on the PC and flash any app. Build output (`build/`, `.pio/`,
`managed_components/`, `*.bin`) is made by the first build.

## Already on the deck (no need to download)

These live on the **Cardputer's SD card** (and some in the chips' flash). They were made on the old
build machine, so you don't need their sources on the PC until you want to rebuild one.

| On the SD card | What | Made from (on a PC, only to rebuild) |
|---|---|---|
| `/tinydeck/apps/<Name>/` | every SD app's `cardputer.bin`, `cyd-s3.bin` (and old `cyd.bin`), `info.txt` | building the app, then `home/tinydeck-home/tools/sdapps.py` or the app's `tools/pack.sh` |
| `/maps/<City>/` | Maps packs | OSM extracts from Geofabrik → `apps/tinydeck-maps/tools/mkmap.py` (downloads them itself into `data/osm/`, ~370 MB used) |
| `/wiki/simple/` | Wiki / Ask / MicroKnowledge's encyclopedia | the Simple English Wikipedia dump → `apps/tinydeck-wiki/tools/mkwiki.py` (`data/wikidata/`, ~0.8 GB) |
| Academy's course pack | every Wikibooks book with figures and formulas | Kiwix Wikibooks ZIM + SQL tables + MathJax, see `apps/tinydeck-academy/README.md` (`data/academy/`, **~11 GB**: zim 4.5, cache 3.5, pack 1.9, dump 1) |
| MicroKnowledge's library | notes, courses, references, flash cards | `apps/tinydeck-knowledge/content/` **is** in git; it's copied to the card by its pack step |
| `/notes/`, `/code/`, `/Documents/` | your notes, Lua files, documents | made on the deck: back them up from the card if you care about them |
| `/gbduo/roms/`, `/gbduo/saves/` | your Game Boy ROMs and saves | your own cartridges: never in git |
| `/microai/config.txt` | MicroAI's API key and settings | written by the app; **holds your key, keep it off git** |
| Etsy's tokens | the Etsy app's login | `apps/tinydeck-etsy/cardputer/tools/etsy_setup.py` with your own Etsy developer app |

Settings kept in the chips' flash (NVS), not on the card and not in git: Wi-Fi networks, brightness, time
zone, battery calibration, the CYD-S3's VCOM, rotation and link wire order, Tilt's axes, high scores, and
**the screens' fit**: Rollaway's G screen saved *offset 6.5 mm, gap 20.0 mm* (NVS `rollaway`/`set`), which
Pinball reads too. Its default art is drawn for that fit (`apps/tinydeck-pinball/tools/geo.py`).

## Left on the old build machine (not needed to start)

| Folder | Size | What | When you'd want it |
|---|---|---|---|
| `data/academy/` | 11 GB | Academy's sources and pack (above) | rebuilding the course pack |
| `data/wikidata/` | 0.8 GB | the Wikipedia dump and the Wiki pack built from it | rebuilding the Wiki pack |
| `data/osm/` | 0.4 GB | OSM extracts | new or updated cities (mkmap.py redownloads them) |
| `data/gbroms/` | small | free Game Boy test ROMs (links in the README) | `systems/gbduo2/build.sh test` |
| `data/backups/2026-12-11/` | 45 MB | full flash dumps of the Cardputer and CYD-S3 before the SD-app move | restoring a chip; **holds Wi-Fi passwords: never publish** |
| `esp32/backup/`, `esp32/firmware-library/`, `esp32/release/` | 0.5 GB | older flash backups and prebuilt images | history only |
| `esp32/tools/micropython/` | 0.5 GB | MicroPython v1.29.0 + the patch in `esp32/tools/` | rebuilding SnakeByte (README: *Only for some parts*) |
| `home/tinydeck-home/release/` | 47 MB | the last SD-card tree, full images, and **`builtin/{flight,groove,snakebyte}.bin`** | `sdapps.py` copies those three as the Cardputer halves of Flight, Groove and SnakeByte. On a new PC, build Flight and Groove from `apps/` and SnakeByte with `esp32/tools/build_firmware.sh`, then put the `.bin` files in `release/builtin/` (or copy the old ones over) |
| `third-party/NucleoOs/` | 4.4 GB | someone else's project, kept for reference | never needed |
| `hardware/` | 2 MB | the 3D-printed case (STL), private by choice | printing a case |

## Quick checks on the new PC

```sh
home/tinydeck-home/tools/which.sh            # which board is on /dev/ttyACM0: "cardputer" or "cyd-s3" (both are S3s)
apps/tinydeck-pinball/cardputer/build.sh     # an ESP-IDF build
(cd apps/tinydeck-pinball/cyd && ~/.pio-venv/bin/pio run -e cyd-s3)   # a PlatformIO build
```

Always run `which.sh` before flashing: the Cardputer and the CYD-S3 both appear as `/dev/ttyACM0`.
SD apps are installed over USB while Home is on its home screen:
`esp32/tools/venv/bin/python home/tinydeck-home/tools/push.py <folder holding tinydeck/> /dev/ttyACM0`.
