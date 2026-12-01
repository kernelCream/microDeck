# TinyDeck Groove

A pocket groovebox for the **TinyDeck**: an M5Stack Cardputer ADV (ESP32-S3) plus a CYD
(ESP32-2432S028) on its EXT header. Both chips work: the S3 makes all the sound, the CYD is the
touch surface, and the wire between them carries only musical events, never pixels.

## Beat Quest: learn by playing
You start on the **home screen**, with three choices on either screen:

- **Beat Quest:** 16 short lessons in 4 chapters (First Beat, Groove, Notes, Song). **Beep**, a
  boombox coach on the Cardputer whose speaker eyes thump with the music, explains one idea at a
  time. The CYD shows the goal, glowing ghost pads where to tap, and dims everything you don't need
  yet. Lessons earn up to 3 stars (fewer when you use hints: Tab or the HINT button) and XP; you
  level up from Newcomer to Legend. Styles unlock chapter by chapter: House, then Lo-fi, Trap,
  Synthwave and Chip.
- **Copy That Beat:** endless ear training. Beep plays a beat with the grid hidden, you rebuild it,
  and CHECK scores you. Two stars or more takes you to the next level, with more drums each time.
- **Studio:** the full groovebox, free play.

## What it does
- **8 tracks:** KICK, SNARE, CLAP, HAT, PERC (tom / rim / cowbell / blip), BASS, LEAD, CHORD. All
  synthesized, with no samples.
- **5 styles:** Lo-fi, House, Trap, Synthwave and Chip. Each sets the kit, sounds, tempo, swing and
  scale.
- **Dice:** G0 or `n` makes a whole new beat in the style; `b` re-rolls one track. Bass and lead
  always follow the chords, so a roll still fits.
- **Always in key:** notes are scale degrees, so nothing you play is wrong.
- **Effects:** sidechain pump from the kick, tempo-synced delay, reverb, a DJ filter and space on the
  XY pad, stutter (1/16, 1/8), crush, and lo-fi dust and crackle.
- **Song building:** 8 patterns (A-H) that switch at the bar line and can be chained (A-B, A-D, A-H).
  Songs autosave every 20 s; you can also save and load them on the SD card (`/tinydeck/songs`).

## The big screen (CYD, touch)
| View | |
|---|---|
| BEAT | 8x16 grid. Tap to toggle, drag to paint, hold for accent then rolls x2/x3/x4. Pads flash as they play. Tap a track name to select it, hold it to mute. Spectrum bars underneath. |
| NOTE | Piano roll for BASS / LEAD / CHORD, labelled with real note names (or chord degrees). Tap the top or bottom label to scroll. |
| FX | XY pad: left low-pass, right high-pass, up adds space. Hold STUTTER, toggle CRUSH, DICE. |
| MIX | Eight faders with live meters, plus mute and solo. |

The top bar has play, tempo (drag sideways), patterns A-H and the views.

## The small screen and keyboard (Cardputer)
The screen shows a live oscilloscope of the real output, the selected track's knobs and its 16 steps.

| Key | |
|---|---|
| `a s d f g h j k l ; '` | piano, scale degrees 0-10 (Shift = accent) |
| `q w e r t y u i o p [ ]` | piano, an octave up |
| `z` / `x` | octave down / up |
| `1`-`8` | select track (Shift+number = mute) |
| Space / Enter | play-stop / record (live notes land on the nearest step) |
| `Fn`+`;` `.` | turn the focused knob (Shift = faster) |
| `Fn`+`,` `/`, Tab | choose a knob / switch knob page |
| `-` `=` | tempo (Shift = 5 BPM steps) |
| `b` / `n` / G0 | dice the track / new beat |
| `,` `.` | previous / next pattern |
| `m` / `/` | mute / solo the track |
| `c` / `v` | copy / paste pattern |
| Del / `Fn`+Del | clear track / clear pattern |
| `` ` `` | menu: style, key, scale, tempo, swing, volume, chain, new song, save, load, flip the big screen |
| Ctrl+S | save the song |

## Build and flash
- Cardputer: `cardputer/build.sh merged` builds `cardputer/release/TinyDeckGroove-CardputerADV.bin`
  (write it at 0x0). ESP-IDF 5.5.
- CYD: `cd cyd && pio run -e cyd -t upload`, with the Cardputer unplugged. On first boot it asks for
  three touches to calibrate; hold BOOT at power-on to do it again.

`docs/demos/` has WAV renders of each style straight from the engine, rendered on a PC.

## Licences
Everything here is original code, apart from LovyanGFX (FreeBSD licence) and ESP-IDF / Arduino-ESP32
(Apache 2.0). There is no NucleoOS or emulator code, so it can be sold.
