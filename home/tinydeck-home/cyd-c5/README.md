# TinyDeck Home on the CYD-C5

The top screen's side of TinyDeck Home, built for the **NiceMCU-C5 2.8" IPS**
(github.com/NiceMCU-01/NiceMCU-C5-2.8IPS; the board's silkscreen says C5E-DEV), which replaces the
classic CYD (ESP32-2432S028). It uses the same sources as `../cyd/src` and the same link: the
Cardputer can't tell the difference, except that the C5 now says which chip it is (`L_YCHIP`).

![home](docs/home.png) ![system](docs/system.png)

Status, 2026-12-08: flashed on the board and tested over USB, with the PC playing the Cardputer.
These work: pages (home, menus, System, saver, text), touch sent up the link, uploads into the "sd"
slot (wrong-chip images refused), launching an app into "sd", and `!TDHOME!` back. **Not yet tested
with the real Cardputer on the UART cable.**

## Wiring

The board has a 4-pin **UART** connector wired like the CYD's P1: **VIN (5 V, through a protection
FET), TXD, RXD, GND**. TXD/RXD are UART0, IO11 (TX) and IO12 (RX), behind 1 kΩ, and shared with the
board's CH340, exactly as on the CYD.

Wire the Cardputer's G3 and G4 to the UART connector's two data pins either way round, plus 5 V and
GND:
- as labelled: G3 (TX) → RXD, G4 (RX) ← TXD
- swapped: G3 → TXD, G4 → RXD

The C5 tries the labelled order and the swapped one in turn until frames arrive, then keeps the one that
worked (NVS `c5link`/`swap`). Swapped, it transmits on IO12, where the board's CH340 also drives the line;
the C5's pin is the stronger, but the labelled order is the cleaner one if you rewire some day.

The waiting screen shows the pins in use and how many bytes have come in.

The board has two USB-C ports: one goes to the CH340 (UART0, the link's wires), the other is the
C5's native USB (the console used here).

| Part | Pins |
|---|---|
| ST7789 240×320 IPS | SCK 6, MOSI 7, CS 5, DC 4, backlight 25 (PWM), reset = chip EN; **no MISO** |
| CST816D touch (one finger) | SDA 24, SCL 23, INT 1, reset = chip EN, address 0x15 |
| Link (UART0) | TX 11, RX 12, 2 Mbaud |
| microSD (SPI) | SCK 9, MOSI 10, MISO 8, CS 13. **CS is USB D-:** no USB console while the SD card is used |
| I2C header | IO2 SDA, IO3 SCL (the C5's LP-I2C pins): sensors, e.g. an IMU |
| 3-pin headers | IO0, IO15 |
| Speaker amp | IO26 |
| WS2812 RGB LED | IO27 |
| BOOT key | IO28 (also the CH340's auto-boot line) |

Touch mapping: rallyC5's two-tap setup on this board stored it in NVS `rc5`/`tcal`, and Home reads
it from there. The defaults in `lgfx_cyd_c5.h` are the same numbers.

## Build, flash, test

```
cd home/tinydeck-home/cyd-c5 && . ~/esp/esp-idf/export.sh
idf.py set-target esp32c5      # first time only
idf.py build && idf.py -p /dev/ttyACM0 flash      # the C5's native USB port
```

Flashing writes the factory slot and resets otadata, so the board boots Home.

How it's built:
- `main/c5_main.cpp` runs `../cyd/src`'s `setup()` / `loop()`.
- `components/arduino_compat` supplies the Arduino calls those files use on ESP-IDF 5.5: millis,
  Serial on UART0, Preferences, the WiFi scan, ESP.\*.
- `CYD_C5` selects `lgfx_cyd_c5.h` instead of the classic board header.
- The classic CYD build (`cd ../cyd && pio run -e cyd`) is unchanged and still builds.

**No Cardputer needed for tests:** link frames sent to the USB port are handled as if they came over
the UART, and the answers go back over USB too.

```
tools/c5link.py page home 3 out.png     # put it on a page (home/menu/saver/sys/text), save a screenshot
tools/c5link.py tap 160 140             # tap; prints the L_TOUCH frame it sends
tools/c5link.py upload some_cyd.bin     # an app's CYD half into "sd", as the Cardputer sends it
tools/c5link.py info                    # running slot, memory, link counters
```

Use `esp32/tools/venv/bin/python`. pyserial's default DTR/RTS is safe; clearing them one at a time
resets the C5.

## What changed in the shared sources

- `shared/link.h`: new message **`L_YCHIP`** (`CydChip`: kind, cores, PSRAM, "sd" slot size) and
  `cyd_dir()`. A CYD that never sends `L_YCHIP` is a classic one, so old CYD firmware still works.
- `cyd/src/main.cpp`:
  - sends `L_YCHIP` with its vital signs once a second;
  - checks an uploaded image's **chip ID on its first block**, so a classic CYD half is refused at
    once instead of after a 20-second copy (and the reverse on the classic CYD);
  - `touch_begin()` / `CYD_ROTATION` come from the board header;
  - Home answers `!TDHOME!` when it isn't running from the factory slot.
- `cyd/src/lgfx_cyd.h`: includes `lgfx_cyd_c5.h` under `CYD_C5`; the classic board code is unchanged.
- `cyd/src/radio.cpp`: Classic Bluetooth only where the chip has it. **The C5 has no Classic BT.**
- `cyd/src/sys_cyd.cpp`: one core, no light sensor, the board's name, PSRAM and 802.15.4 flags.
- `shared/gfx.h`: `gfx_push_hook()`. It is unset everywhere except here, where it keeps a copy of
  the screen for USB screenshots.
- Cardputer (`cardputer/main`): sends the attached CYD's half. Built-ins come from
  `/sd/tinydeck/cyd-c5/<name>.bin`, SD apps from `<app>/cyd-c5.bin`; the classic CYD still gets
  `cyd/` and `cyd.bin`. **Built, but not flashed to the Cardputer yet.**

## Classic CYD vs CYD-C5, measured

| | CYD (ESP32-2432S028) | CYD-C5 |
|---|---|---|
| CPU | 2 × Xtensa LX6 240 MHz, **hardware float** | **1 ×** RISC-V 240 MHz, **no FPU** (rv32imac) |
| Internal RAM | 520 KB, ~240 KB free under Home | 384 KB, **~140 KB free** under Home |
| PSRAM | none | **8 MB** |
| Flash | 4 MB ("sd" slot 768 KB) | **16 MB** ("sd" 4 MB, gbcart 4 MB, 4.9 MB `store` free) |
| Screen | ILI9341 TN, resistive XPT2046 (calibration) | ST7789 **IPS**, **capacitive** CST816D (one finger, gestures) |
| Radios | Wi-Fi 4 2.4 GHz, BT Classic, BLE 4.2 | **Wi-Fi 6, 2.4 + 5 GHz**, BLE 5, **802.15.4** (Thread/Zigbee); **no BT Classic** |
| Extras | LDR, RGB LED (3 pins), speaker | WS2812, speaker amp, BOOT key, I2C header, CH340 + native USB |
| Home System page | — | 33 fps, UI 64% busy |
| Home, scrolling the apps | — | **31–35 fps** (8 fps with the CYD's way of drawing; 14 fps with whole frames in PSRAM) |
| Home, still | — | 25 fps, UI 36% busy |
| Float on the C5 | — | sqrt + divide ≈ 4.8 µs (software); rallyC5: one rally physics step 4.9 ms |

**Performance:** the C5 is not faster at everything. It has more memory, more flash, a better
screen and better radios. For integer and UI work it is about as fast as one of the old CYD's two
cores. For anything float-heavy it is several times slower, because floats run in software. The
rallyC5 test measured this on this exact board (see `rallyC5/README.md`).

## How the C5 draws (and why)

Measured on the board with the `bench` console command:
- **Drawing into PSRAM is slow:** filling a 320×240 frame there takes 11 ms. Anti-aliased shapes and
  icon blending read pixels back, so they are several times slower in PSRAM than in internal RAM.
  Frames are therefore drawn in **48-row strips in internal RAM**. Two strip buffers take turns: one
  goes to the panel by **DMA** while the next is drawn, and strips that didn't change aren't sent
  (`Screen::begin_double` in `shared/gfx.h`). The SPI runs at 80 MHz.
- **Making an icon's mask is slow without an FPU:** it's distance-field maths, the big tile took about
  12 ms before its mask was cached. The C5 keeps a 512 KB mask cache in PSRAM, and makes every home
  mask (each app's big tile, the dock at 18–22 px) while it waits for the Cardputer
  (`cyd_home_prewarm_step`). Scrolling only blits.
- **The backlight follows a square-root curve** of the Settings brightness, full at 100%.

Console: `bench` (drawing costs), `status` (the last L_STATUS received), `info`, `shot`, `tap X Y`.

## How the architecture should change

1. **One source tree, two boards (started here).** Each CYD half gets a `CYD_C5` build next to the
   classic one: a board header for display, touch and link, plus the compat layer.
   - Packing: `tools/sdapps.py` should pack `cyd-c5.bin` beside `cyd.bin`, and
     `/tinydeck/cyd-c5/` beside `/tinydeck/cyd/`.
   - 21 CYD halves need it:
     - 9 Arduino/PlatformIO (Etsy, Flight, Groove, Keeper, Maps, Notes, Pinball, Rally, dark116,
       cyd-mirror). These can reuse this compat layer as Home does.
     - 12 ESP-IDF with their own `ili9341.cpp` (Academy, Clump, Code, Curbside, Sky, Suncoast,
       Tilt, Umbra, Wiki, Writer, GBDuo 2). These need an ST7789 variant of that driver and the
       CST816D touch.
   - Until an app has a C5 build, the deck runs its Cardputer half alone, as it does today when
     the CYD half is missing.
2. **Put work where its hardware is.**
   - The C5 is the memory and screen chip: documents, map tiles, picture caches and fonts live in
     its PSRAM.
   - Float-heavy work (3D, physics, astronomy) stays on the Cardputer's S3, which has an FPU and
     two cores, or gets rewritten in fixed point for the C5. The C5 has fast integer multiply and
     divide, and the renderers already rasterize in fixed point. Their transforms and setup are
     the float parts.
   - Streaming pixels isn't an option: the 2 Mbaud link carries about 1.6 full frames a second.
3. **Use the 16 MB flash.**
   - The `store` partition (4.9 MB) can keep assets on the top screen's side: fonts, picture and
     tile caches, pinball/flight data. The Cardputer sends them once (with a CRC check, as the "sd"
     slot already does) and never again.
   - The 4 MB "sd" slot fits bigger CYD halves; gbcart doubles to 4 MB.
4. **Tear-free frames.** `Screen` can already hold a whole frame; on the C5 that frame fits in
   PSRAM, so a page can be drawn once and sent in one go. Worth trying with the SPI at 80 MHz
   (IO6/IO7 are the C5's IOMUX SPI pins); it's 40 MHz now because there's no MISO to verify the
   speed by reading back.
5. **Radios.**
   - The C5 can lend **5 GHz Wi-Fi** (Wi-Fi Lab's scans and channel monitor on 5 GHz), BLE 5
     scanning, and an **802.15.4 sniffer** (Zigbee/Thread) as a new tool.
   - The Classic-BT page has to hide when `cyd_kind()` is the C5.
6. **Touch.** Single-finger capacitive touch reports swipes itself (CST816D gesture register):
   back swipes and scrolling get easier and need no calibration. It can't do two-finger input, so
   games on the top screen need one-finger controls.
7. **New hardware to use.** The WS2812 as a notification light, BOOT as a hardware back key, and the
   IO2/IO3 header for a tilt sensor on the top screen.
8. **Link speed.** Both the C5 and S3 UARTs go well past 2 Mbaud. A faster link (4 Mbaud) would
   speed up CYD-half uploads, which take about 25 s for 1.2 MB over USB here. It needs a test on the
   real cable.

## Apps ported so far

| App | Build | Result |
|---|---|---|
| Flight | `apps/tinydeck-flight/cyd-c5` (same `cyd/src`, `CYD_C5`) → SD `/tinydeck/cyd-c5/flight.bin` | Works (link, launch, touch), but **1–2 fps**. Each frame: ~190 ms making terrain (float noise), ~200 ms marching the voxels (float). The old CYD does both with an FPU on two cores. |

The C5 board support every port uses is in `components/cyd_c5_board` (panel, touch, backlight),
`components/arduino_compat` (Arduino calls, the link's Serial, which reads the pin order Home found)
and `components/LovyanGFX`. An app's `cyd-c5/CMakeLists.txt` points `EXTRA_COMPONENT_DIRS` here.

**Float-heavy CYD halves don't suit the C5.** They need a fixed-point rewrite of their hot loops, or a
top board with an FPU. The NiceMCU-S3-2.8IPS has the same 2.8" ST7789 IPS screen and CST816 touch,
with an ESP32-S3 (2 cores with FPU), 8 MB PSRAM and 16 MB flash.

## Next steps

1. Flash Cardputer Home (`cardputer/build.sh flash`), wire the C5 in, and check the link on the
   real cable.
2. Port the CYD halves, starting with the light ones: Notes, Etsy, dark116, Maps, cyd-mirror.
3. Then the rest, with fixed-point work where the 3D needs it.
