# GBDuo

A Game Boy and Game Boy Color emulator firmware for the **M5Stack Cardputer ADV**, with the game
on the **CYD** wired to the EXT header and the Cardputer's own screen as the companion screen, in the
spirit of the DS and of the AYN Thor's community dual-screen layouts.

- **CYD (big screen):** the game, scaled to 266x240 (smooth or sharp), 240x216 (1.5x) or stretched.
  Tap it to open the menu. Outside a game it shows the selected cartridge's card (box art, system,
  mapper, sizes, extras) and progress.
- **Cardputer (small screen):** companion pages, changed with `[` `]`:

| Page  | What it shows |
|-------|---------------|
| KEYS  | The keyboard as a map. Game keys are in colour and light up while held, with a legend. |
| INFO  | Box art, cartridge, core, play time, speed and the CYD's frame rate. |
| GUIDE | Your walkthrough text for the game. `Fn+;` / `Fn+.` scroll. |
| MAPS  | Your pictures for the game. `Fn`+arrows pan, `Fn+Enter` fits, `Fn+[` `Fn+]` change picture. |
| SAVES | The four save-state slots with thumbnails. |

Without a CYD the game runs on the Cardputer's screen instead.

### The CYD firmware

The CYD runs `~/Documents/cyd-mirror` (env `cyd-p1`). It has a game-stream mode for GBDuo
(`A5 7C` frames): palette indices, only the 16-pixel segments of rows that changed, run-length
coded, scaled on the CYD. The 2 Mbaud link is ~200 KB/s, so raw 16-bit pixels would manage only a
few frames a second. A full Game Boy frame is ~4 KB this way, and unchanged parts cost nothing. The
game itself always runs at full speed; the CYD shows as many frames as the link carries.

## Controls

| | |
|---|---|
| D-pad | `E S A D`, or the printed arrows `; , . /` |
| A / B | `K` / `J` |
| Start / Select | `Enter` / `Space` |
| Fast forward | hold `Tab` |
| Menu | `` ` `` (Esc), `Del`, the G0 button, or a tap on the CYD |
| Volume | `-` `=` |
| Quick save / load (slot 1) | `Fn+S` / `Fn+L` |
| Companion pages | `[` `]`, scroll / pan with `Fn`+arrows |

`Fn` is the companion pages' layer: while it is held, no key reaches the game.

In the library, type to search, arrows to move, `Enter` to play, `Tab` (or G0) for settings.

## SD card

```
/gbduo/roms/            your .gb / .gbc files (also found in /roms, /gb, /gbc, the card root)
/gbduo/saves/           battery saves (.sav, VBA/mGBA compatible), save states (.st1-.st4)
/gbduo/guides/<rom>.txt walkthrough text for the GUIDE page (.md works too; # lines are headings)
/gbduo/guides/<rom>/    pictures for the MAPS page: .jpg, .bmp, .png, .qoi
/gbduo/art/<rom>.png    box art for INFO and the library (.jpg / .bmp too)
```

`<rom>` is the ROM's file name without its extension, e.g.
`Pokemon - Crystal Version (USA).gbc` uses `guides/Pokemon - Crystal Version (USA).txt`.
An existing `.sav` next to the ROM is picked up the first time.

Large maps: JPG and BMP draw fastest. PNG works, but its decoder needs a lot of RAM, so a big
Color game may not have room for it.

## How it works

- **Cores**: Peanut-GB for the Game Boy and Walnut-CGB for the Color (both MIT), with the
  NucleoOS accuracy patches (see `components/gbcores/README.md`). Sound is minigb_apu.
  The interpreters run from IRAM.
- **ROMs** are copied once from the SD card into a 6 MB flash partition and memory-mapped, so the
  emulator reads them through the cache with no SD traffic while playing. Several cartridges stay
  cached, and the least recently played one makes room. The first launch of a cartridge takes a few
  seconds (progress on both screens). Later launches start at once.
- **Core 1** runs only the emulator: one frame, then its sound, paced by the speaker's DMA ring.
  Auto frame skip leaves pictures out when it falls behind. **Core 0** scales and sends each frame to
  the panel (smooth 15/16 fit, sharp, 1:1 crop, or stretch), polls the keyboard every 4 ms, and
  drives the CYD.
- **The CYD** needs no new firmware. It already speaks the NucleoOS panel link (`A5 6B` frames,
  2 Mbaud on G3/G4) in `~/Documents/cyd-mirror`. LovyanGFX drives it as an ILI9341 over that link,
  pages are drawn in 16-row bands, and only bands that changed are sent. Touch comes back over the
  same link. Calibration runs the first time; redo it in Settings.

## Build and flash

```
./build.sh            # ESP-IDF v5.5 in ~/esp/esp-idf
./build.sh merged     # release/GBDuo-CardputerADV.bin, one image to write at 0x0
./build.sh flash      # PORT=/dev/ttyACM0
```

Flashing replaces whatever is on the Cardputer, so back up first:
`esptool --chip esp32s3 -p /dev/ttyACM0 read-flash 0 0x800000 backup.bin`.
To flash a running app that esptool cannot reset, hold G0 while plugging in.
