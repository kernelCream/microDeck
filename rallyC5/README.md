# rallyC5: TinyDeck Rally on the NM-CYD-C5 (test, paused)

A standalone test copy of `apps/tinydeck-rally` running on one board: the **NiceMCU-C5 2.8" IPS**
(github.com/NiceMCU-01/NiceMCU-C5-2.8IPS; ESP32-C5, capacitive touch). I first took it for the
NM-CYD-C5, whose docs are used below; corrections are marked, with touch controls and optional tilt. Started 2026-12-08 and paused
on purpose. The plan is to **replace the classic CYD in the two-screen deck (Cardputer ADV + CYD)
with this C5 board**, and to use what this work found. The original rally app is untouched.

State when paused: it builds, flashes, boots, sets up touch, shows the stage list, loads a stage
and drives with touch. Frame rate is about **2–3 fps**, because one FPU-less core does both
physics and rendering (see below).

## The board (found on this unit, 2026-12-08)

`esptool` reports an ESP32-C5HR8 rev 1.2: single RISC-V core at 240 MHz, **no FPU**
(rv32imac), 8 MB PSRAM, 16 MB flash (Boya), Wi-Fi 6 2.4/5 GHz, BLE 5, 802.15.4, USB-Serial/JTAG
on `/dev/ttyACM0`.

The vendor schematic (github.com/Yverr0y/NM-CYD-C5, v1.0) shows the **resistive** XPT2046
version. This unit is the **capacitive CST816D** version, and some pins differ. The pins below
were read out of the factory self-test firmware (disassembled from the flash backup) and then
confirmed by I2C scans:

| Part | Pins |
|---|---|
| ST7789 240×320 (SPI2) | SCK 6, MOSI 7, MISO none, **CS 5, DC 4**, BL 25 (PWM), RST = chip reset |
| ST7789 settings | inversion **on** (Adafruit init), RGB order, factory rotation MADCTL 0xC0 |
| CST816D touch, one finger | I2C **SDA 24, SCL 23**, address 0x15; read reg 0x01, 6 bytes; reg 0xFE=1 stops auto-sleep |
| Speaker | IO26 (amplifier; LEDC square waves, no DAC) |
| RGB LED | WS2812 on IO27 |
| BOOT key | IO28 (low = pressed) |
| I2C header | **IO2 SDA, IO3 SCL** (corrected: the NiceMCU schematic; 9/8 are the SD card here) |
| microSD | **SCK 9, MOSI 10, MISO 8, CS 13 (= USB D-: no USB console while it's used)** (corrected) |
| GPIO1 | the touch panel's INT |

**No motion sensor on the board.** Scans found only the touch panel (0x15). Tilt needs an add-on
sensor on the IO2/IO3 I2C header (see `main/tilt.cpp`; the pins were corrected in `board.h`).

The C5 has only one hardware I2C controller (plus LP I2C on fixed pins 2/3). Touch uses it, so
CN1 is bit-banged.

Factory flash backup: `data/backups/cyd-c5-original-2026-12-08.bin` (16 MB, full chip).
Restore: `esptool.py --chip esp32c5 -p /dev/ttyACM0 write_flash 0 data/backups/cyd-c5-original-2026-12-08.bin`

## Performance measured on the C5 (the important part for the deck plan)

| What | C5 |
|---|---|
| `car.step` as shipped (500 Hz, 2 ms budget) | **4.9 ms**, so the physics task starved everything |
| `Stage::ground` / `Stage::road` / `natural` | 158 / 121 / 31 µs before; 132 / 95 / 31 µs after the road pre-check |
| `car.step` after ground cache + road pre-check | 1.4–2.0 ms per step |
| sqrt + divide (soft float) | ~4.8 µs |
| Full-res frame (320×240), physics running | ~470 ms (1–2 fps) |
| Half-res frame (160×120, 2× upscaled) | ~370 ms (2–3 fps) |

Last half-res profile (µs, with physics preempting): near terrain fill 110–166k, transforms
~50k, trees/objects ~20–35k, road build ~22k, bands ~150k (terrain ~95k, sprites ~44k).

**For the deck plan:** as a 3D renderer, the C5 is *weaker* than the classic CYD (ESP32: two
cores with hardware single-precision FPU). The render code is all float. Moving physics back to
the Cardputer, as in the two-screen setup, frees the ~40% the physics took here. At an estimated
4–5 fps the renderer would still be too slow without a fixed-point rewrite of `render.cpp`, or a
much simpler scene. What the C5 adds: 8 MB PSRAM (whole-frame buffers, big caches, stage data),
16 MB flash, capacitive touch, 5 GHz Wi-Fi 6, a speaker, and the BOOT key. It is a better fit for
apps that are UI, maps, text or 2D than for the rally 3D view.

## What changed from apps/tinydeck-rally

- `main/game.cpp`: physics at **200 Hz** (dt 5 ms; the PC bot test shows 4 ms and 5 ms stay
  stable, with stage times in the usual range). Added `snapshot()` for drawing and `phys_us`.
- `main/car.cpp`: each wheel keeps a **ground plane** and re-queries after 30 cm; each body
  corner keeps a flat height and re-queries after 50 cm. The road texture noise is still added
  every step.
- `main/stage_impl.h`: `pq` road points in quarter metres. An integer test in `road2` skips
  segments out of reach, with exactly the same results.
- `main/render.h` / `camera.h`: **RW 160 × RH 120** (half res); `fpx` scales with `RW`.
- `main/render.cpp`: profiling timers (`g_rt`).
- New: `touch.*` (CST816D + two-tap setup that works out the axes, kept in NVS "rc5"),
  `tilt.*` (optional CN1 sensors: MPU-6050/6500, QMI8658, LIS3DH, ADXL345), `input.*` (touch and
  tilt controls), `sound.*` (LEDC beeps), `main.cpp` (display, HUD in each band, touch menus,
  test console), `board.h` (pins).
- `components/LovyanGFX` is **1.2.36** (the first versions with ESP32-C5 support; 1.2.7 has none).
  The CJK font sources are removed, as in the other copies.

## Controls (one finger, so the throttle is automatic)

- Touch mode: hold left or right of centre to steer (further out = more), hold **BRAKE** at the
  bottom centre to brake or reverse.
- Tilt mode (needs a sensor): tilt to steer, hold the left half to brake, the right half for the
  handbrake.
- Tap the top left (or press BOOT) to pause; tap the top right (speed) to change the camera.
- First boot: tap two crosses to set up touch. "Set up touch again" and "Screen: turned round"
  are in Settings.

## Build, flash, test

```
cd rallyC5 && . ~/esp/esp-idf/export.sh
idf.py set-target esp32c5   # first time only
idf.py build && idf.py -p /dev/ttyACM0 flash
```

`tools/c5.py` talks to the USB test console, so testing needs no finger
(`esp32/tools/venv/bin/python`):
`shot out.png`, `stat` (fps, physics µs, frame profile, touch setup), `tap X Y`, `hold X Y MS`,
`swipe ...`, `skipcal`, `boot`, `bench`, `log SECONDS`.

Notes:
- pyserial's default DTR/RTS (both up) is safe. Clearing them one at a time resets the C5.
- The console uses the USB-Serial/JTAG driver: non-blocking reads don't work without it.

Other tools:
- `tools/host/cartest.cpp`: the bot on every stage. `DT=0.005 ./build/cartest` checks physics at
  another time step. Build: `g++ -std=c++17 -O2 -w -I../../main -o build/cartest cartest.cpp ../../main/car.cpp`
- `tools/probe/`: the I2C scan firmware used to find the touch bus.

Screenshots from the board: `tools/screenshot-stages.png`, `tools/screenshot-driving.png`.

See also `home/tinydeck-home/cyd-c5/README.md`: Home runs on this board now, and that README has
the board's full pin map and the plan for the deck.

## If this is picked up again

1. Deck version: the C5 replaces the CYD as the renderer (link on UART as before). Physics stays
   on the Cardputer, and the C5 renders only. Check the UART pins free on this board (the vendor
   docs list 4/5 and 11/12).
2. Speed: make the terrain grid fill cheaper (`level_fill` calls `Stage::sample`: 3 ground queries
   per vertex; slopes could come from neighbouring vertices). Use fewer or shorter terrain levels.
   Convert `level_transform` and the rasterizer setup to fixed point.
3. Use the PSRAM: build whole frames there, or cache the whole stage's terrain heights at load.
