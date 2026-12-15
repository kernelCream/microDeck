# GBDuo 2

Game Boy and Game Boy Color on both screens of the deck, built from GBDuo. GBDuo ran the game on
the Cardputer and streamed the picture to the CYD, and the 2 Mbaud link limited what reached the big
screen. **GBDuo 2 runs the game on both chips at once, in lockstep.**

- **The CYD runs the game and draws it.** It scales the picture on its own panel at 80 MHz, so there
  is no picture traffic on the link.
- **The Cardputer runs the same game, frame for frame.** It has the keys, the speaker, the SD card,
  the battery saves and save states. Because its copy of the console is identical to the CYD's, its
  screen can show the picture too, plus guides, maps and live values read from the game's memory.
- **Only the buttons cross the link while you play**: about 30 bytes a frame each way. Each frame
  repeats the last 16 frames' buttons, so lost bytes cost nothing. Every 32 frames both chips hash what the
  game can see (CPU, timers, memory, banks, sound chip, cartridge RAM) and compare. If the hashes
  differ, or the CYD restarted, the Cardputer copies its console across again (50-85 KB: a quarter to
  half a second at 2 Mbaud).

## Screens

**CYD (top):** the game. Scaling is set in Settings > Screen:

| Mode   | Size    | |
|--------|---------|---|
| Smooth | 266x240 | bilinear, the shape kept (default) |
| Sharp  | 266x240 | hard pixels with only their edges blended, so no uneven pixel sizes |
| 1.5x   | 240x216 | smaller; the one to use if the panel only runs at 40 MHz |
| Stretch| 320x240 | the whole panel |

The picture is dimmed while the pause menu is open. A tap on the CYD opens the menu. Outside a game,
the Cardputer draws the library card on the CYD through the panel link, as before.

**Cardputer (bottom):** companion pages, changed with `[` `]`:

| Page  | What it shows |
|-------|---------------|
| GAME  | The picture (124x112), the CYD's frame rate, and live values from the game (see below) |
| GUIDE | Your walkthrough text. `Fn+;` / `Fn+.` scroll. |
| MAPS  | Your pictures for the game. `Fn`+arrows pan, `Fn+Enter` fits, `Fn+[` `Fn+]` change picture. With a map byte in the watch file, the page follows you around the game. |
| INFO  | Box art, cartridge, core, play time, speed, and the CYD's frame rate, frame time and SPI speed |
| SAVES | The four save-state slots with thumbnails |
| KEYS  | The keyboard as a map, game keys lit while held |

If the CYD stops answering, the game keeps running on the Cardputer: it switches to the GAME page,
and the CYD rejoins by itself when it answers again. Without a CYD, or with Settings > Second screen
off, the game runs on the Cardputer's screen as in GBDuo.

### Live values

`/gbduo/guides/<rom>.watch` names bytes of the game's RAM, read from the Cardputer's copy:

```
Money  = bcd3 D347        name = type address (hex); types: u8 u16 s8 hex bcd1..bcd4 bits
Badges = bits D356
map    = D35E             MAPS picks the picture whose name starts with this byte in hex
```

`sdcard/gbduo/guides/examples/` has one for Pokémon Red/Blue, taken from the pokered RAM map and not
checked on hardware.

## Controls

The same as GBDuo: D-pad `E S A D` or `; , . /`, A/B `K`/`J`, Start/Select `Enter`/`Space`,
fast forward hold `Tab` (as fast as the CYD keeps up), menu `` ` ``/`Del`/G0/a tap on the CYD,
volume `-` `=`, quick save/load `Fn+S`/`Fn+L`, pages `[` `]`.

## SD card

The same layout as GBDuo (`/gbduo/roms`, `saves`, `guides`, `art`), plus the `.watch` files. Saves
and save states are compatible with GBDuo.

## The first time a cartridge plays on the CYD

The Cardputer sends it over the link (2 Mbaud, at most about 190 KB/s, plus the flash erase: roughly
6-10 s a megabyte) into the CYD's 2.9 MB cartridge cache in flash, with a bar on both screens. After that it starts at once. The least
recently played cartridge makes room when the cache is full.

**Limits on the CYD:** cartridges up to 2.9 MB, and cartridge RAM up to 64 KB (nearly every game:
Pokémon Crystal has 32 KB), because the CYD has no PSRAM. A game past either limit (for example µCity, with 128 KB of RAM)
plays on the Cardputer's screen and says why.

## On the CYD-S3

The same firmware built for the CYD-S3 (`cyd/build.sh s3` -> `cyd/build_s3/`, packed as `cyd-s3.bin`;
Home sends it when the top screen is a CYD-S3). What differs:

- **The panel**: the maker's values for its IPS glass and the VCOM Home tuned (NVS `cyds3`), colours
  inverted, and turned 180 when Home holds the board that way. The library screens the Cardputer draws
  through the panel link keep these: its LovyanGFX's reset, power, VCOM and gamma commands are dropped,
  inversion is taken the IPS way round, and MADCTL as this panel and Home's turn want it.
- **No tearing**: the panel refreshes its own rows, which run across the landscape picture. Each
  finished frame is copied aside (the emulator goes straight on), scaled a column at a time straight
  into the panel's rows, and sent as one DMA stream started where the refresh can't meet it (the
  refresh's scan line is read, 45h). A game scrolling sideways no longer shows a seam.
- **Touch** is the FT6336G (capacitive): a tap opens the menu, as before.
- **The link** is the UART connector (IO43 / IO44), either way round as Home found it.
- **Cartridges** go in Home's 4 MB `gbcart` partition, and cartridge RAM past what fits inside goes in
  PSRAM: no 64 KB limit (µCity plays on the top screen).
- **A log** on the board's own USB (the link is UART0): the refresh's timing, the cartridge store.

## Speed

Measured in Espressif's QEMU, counting ESP32 instructions for one emulated frame (one 60 fps frame
at 240 MHz is about 4 M cycles):

| On the CYD | Instructions a frame |
|---|---|
| Walnut-CGB, double-speed, CPU never halts (blargg cpu_instrs, the worst case) | 2.68 M |
| Walnut-CGB, µCity (double speed) | 1.44 M |
| Peanut-GB, CPU never halts | 1.57 M |
| Sound chip (run on both chips, output thrown away on the CYD) | ≤ 0.02 M |
| Scaling a whole frame, Smooth (on the other core, only for rows that changed) | 1.9 M |

The emulator has core 1 to itself, with the interpreters in IRAM and the cartridge mapped from flash.
Core 0 scales and sends the picture by DMA, following the emulator down the frame, so a frame reaches
the panel a few milliseconds after it is finished. Rows whose source lines didn't change are not
sent. If the CYD falls behind, it runs frames without drawing them to catch up (two in a row at most),
and the Cardputer waits once it is 6 frames behind.

## Layout

| Folder | |
|---|---|
| `cardputer/` | The Cardputer firmware (ESP-IDF, ESP32-S3): GBDuo's UI, library, saves, sound and pages, with the game link added (`main/emu.cpp`, `main/cyd.cpp`, `main/watch.cpp`) |
| `cyd/` | The CYD firmware (ESP-IDF, ESP32): `main.cpp` (link, follower, emulator task), `video.cpp` (display task), `ili9341.cpp` (panel, 80 MHz check), `romcache.cpp`, `touch.cpp`, `selftest.cpp` (QEMU only) |
| `shared/gbcores` | Peanut-GB + Walnut-CGB + minigb_apu (from GBDuo, with lockstep hooks: state regions, hash, peek) |
| `shared/gblink` | The game link: `gl.h` (frames), `leader.*` (Cardputer), `follower.*` (CYD), `console.h` (one frame and its sound, the regions, the hash: one copy of what both chips do) |
| `shared/video` | `scaler.h`, the CYD's scaler (also used by the PC preview and the QEMU bench) |
| `tools/host` | PC tests: `lockstep` (two processes over a lossy link), `cydshot` (the CYD's picture in every mode) |
| `tools/qemu-cyd.sh` | The real CYD firmware under QEMU, driven by the real leader over a loopback |
| `tools/qemu-bench` | Instruction counts per frame on the ESP32 |

## Build, test, flash

```
./build.sh            # both firmwares -> release/GBDuo2-CardputerADV.bin, release/GBDuo2-CYD.bin
./build.sh test       # lockstep over a lossy link, the CYD's picture, the CYD firmware under QEMU
```

ESP-IDF v5.5 in `~/esp/esp-idf`. The QEMU scripts use Espressif's `qemu-xtensa` (`idf_tools.py
install qemu-xtensa`; on this PC its `libslirp` lives in `~/.espressif/qemu-libs`).

Flashing replaces what is on each chip (TinyDeck Home included), so back up first:

```
esptool --chip esp32s3 -p /dev/ttyACM0 read-flash 0 0x800000 cardputer-backup.bin
esptool --chip esp32s3 -p /dev/ttyACM0 write-flash 0x0 release/GBDuo2-CardputerADV.bin
# the CYD, with the Cardputer unplugged (they share 5 V):
esptool --chip esp32 -p /dev/ttyUSB0 read-flash 0 0x400000 cyd-backup.bin
esptool --chip esp32 -p /dev/ttyUSB0 write-flash 0x0 release/GBDuo2-CYD.bin
```

Both chips must run the same build of the cores. The CYD refuses a session whose console layout
differs and says so.
