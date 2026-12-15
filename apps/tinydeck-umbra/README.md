# UMBRA: two worlds, one soul

A pixel-art action-puzzle platformer for the TinyDeck. The **CYD** shows the sunlit **Light world**;
the **Cardputer** shows the same place in the **Shadow world**. Both screens scroll together, and
what you do in one world changes the other.

## The rules of the two worlds

| | Light world (CYD) | Shadow world (Cardputer) |
|---|---|---|
| Walls | brick and timber walls are solid | veil crystal is solid |
| Crates | push them, shoot them, float them, drag them with a finger | their shadows are **solid platforms** |
| Lamps and mirrors | soft golden beams; shoot a mirror to turn it | the same beams **burn**: you, wraiths, thorns (fire spreads) |
| Iron Wardens | can't be hurt: shots glance off | their **hearts** float here: shoot them and the Warden falls |
| Hollows | only a shimmer | can't be hurt, except through their **totem** in the Light, or by a beam |
| Beetles, Spitters | real enemies | silhouettes |
| Wisps, Lurkers | a shimmer | real enemies |
| Water | swim, float crates | dry air (sometimes over thorns) |
| Levers and gates | a lever in either world opens gates in both | |

Phasing is instant and works in mid-air. The screen of the world you're not in is dimmed, and shows
your outline where you would land: cyan if you can cross, red if something solid is there.

## Controls (Cardputer)

| | |
|---|---|
| A / D (or , /) | run |
| L or Space | jump (hold for higher) |
| K | shoot (hold W to aim up, S in the air to aim down) |
| J (or Tab) | **phase** between the worlds |
| W | pull a lever you stand at |
| S + jump | drop through a ledge |
| Enter / ` | pause (continue, restart from shrine, quit) |
| - = | volume |
| [ ] | brightness of both screens |
| Fn + D | frame-rate overlay |
| G0 held 2 s | back to TinyDeck Home |

**Touch (CYD):** tap a lever or mirror to flip it from either world; drag a crate (its shadow moves
on the Cardputer as you drag); tap anywhere else to fire at that spot (in the Light).

**On the CYD-S3** (capacitive glass, no calibration): the same, and two fingers: hold a crate with one
and tap with the other to shoot, or flip a lever or a mirror, without letting go. The link runs at 5 Mbaud
and every frame reaches the panel whole, in step with its refresh, so nothing tears as the camera scrolls.

## Levels

1. **First Light**: phasing, crystal bridges, crate shadows, thorns
2. **The Sunken Mill**: light beams, floating crates, levers across worlds
3. **Hall of Mirrors**: mirrors, sun crystals, totems and Hollows, burning thorns, plates
4. **The Iron Keep**: Wardens and their hearts, Lurkers, mid-air phasing over the abyss
5. **Eclipse**: everything together

Progress, best times and souls are saved on the Cardputer (NVS "umbra").

## Sound

All synthesized on the Cardputer. Each place has a song played in two arrangements at once: major
and bright in the Light world, the same melody in a minor mode with echo in the Shadow. Phasing
crossfades between them in time. `docs/umbra-sound-demo.wav` has every song and effect.

## Layout

- `shared/`: `umbra.h` (the link: one ~300-600 byte snapshot 60 times a second), `level.h` and
  `levels_data.h` (generated), `art_data.h` (generated), `render.cpp` (the pixel renderer both
  chips use: sky, parallax, painted terrain, sprites, beams, water, light, particles, HUD).
- `cardputer/`: ESP-IDF 5.5. `game.cpp` (all the rules, plain C++), `sound.cpp`, `main.cpp`
  (menus, 60 Hz game task on core 0, Shadow-world render on core 1), `wire.cpp`.
- `cyd/`: ESP-IDF 5.5 (no Arduino, to fit a 256 KB slot). Built for the CYD-S3 (`./build.sh s3` ->
  `build_s3/`, `-DCYD_S3`), Home's `boards/cyd_s3_idf.cpp` takes the place of `ili9341.cpp`: the IPS panel,
  frames turned and sent in step with its refresh, the FT6336 touch, the link on IO43/44. `ili9341.cpp` is a DMA driver with
  the same panel settings as the LovyanGFX ones (80 MHz if a read-back check passes). Core 1
  renders, core 0 scales 2x and pushes.
- `tools/levels.txt` + `levels.py`: the levels as ASCII (one grid holds both worlds).
  `tools/author.py` drew levels 3-5. `tools/art.py`: every sprite and the font, as text
  (`art.py preview` writes `docs/sprites.png`).
- `tools/host/`: the real game and renderer on the PC. `./build.sh`, then
  `./play LEVEL SCRIPT` writes screenshots of both screens (`out/*.ppm`; `t<x>,<y>` a finger,
  `T<x>,<y>` a second finger's tap); `l1.txt` and `l2.txt`
  play levels 1 and 2 to the end. `snd.cpp` renders the sound to a WAV.

## Building and flashing

```
cd cardputer && ./build.sh merged     # release/UMBRA-CardputerADV.bin (standalone, at 0x0)
cd cyd && ./build.sh                  # build/umbra_cyd.bin (the classic CYD)
cd cyd && ./build.sh s3               # build_s3/umbra_cyd.bin (the CYD-S3: cyd-s3.bin in the SD app)
```

Inside TinyDeck Home (slot `umbra` on both chips): `~/Documents/tinydeck-home/tools/compose.py`, then
`tools/flash.sh cardputer-home` (partition table, Home and the umbra slot; every other slot and all
data stay) and `tools/flash.sh cyd` (the Cardputer unplugged).
