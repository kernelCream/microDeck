# TinyDeck Maps

Offline city maps for the deck. The CYD on top shows the map: vector tiles drawn on the chip, with street
names along the streets, neighbourhoods, parks, water, transit and places, by day or by night. The
Cardputer below has the SD card: it serves the map, shows a grey overview with the CYD's view in blue,
the street under the map's centre, and search. Everything works with no network.

The maps come from OpenStreetMap. A PC tool makes a pack for a city (Atlanta is made; any city in the US,
Canada or Mexico works the same way) and the pack goes onto the card.

## Keys

| Where | Key | |
|---|---|---|
| Map | `;` `.` `,` `/` held | move (Shift: faster) |
| | `=` `-` | zoom in / out (hold to keep going) |
| | any letter or digit | search, starting with it |
| | Enter | back to the pin |
| | Del | clear the pin |
| | `\` | day / night |
| | Tab or `` ` `` | the cities on the card |
| | Ctrl D | the CYD shows its frame time, memory and tiles |
| Search | type | the places, streets and neighbourhoods matching, nearest and most important first |
| | `;` `.` or Tab | pick: the CYD flies to each one, with a pin |
| | Enter | go there |
| | `` ` `` | back where you were |
| Cities | `;` `.`, Enter | pick, open |
| Anywhere | G0 held 2 s | TinyDeck Home (the view is kept: the city opens where you left it) |

On the CYD: drag to move (it glides on when let go), double-tap to zoom in there, hold to zoom out.

## Making a city

```
~/Documents/esp32/tools/venv/bin/python tools/mkmap.py atlanta          # a city from the list
~/Documents/esp32/tools/venv/bin/python tools/mkmap.py --list           # the list (65 cities)
~/Documents/esp32/tools/venv/bin/python tools/mkmap.py --name Asheville --center 35.595,-82.551 --radius 12
```

It downloads the Geofabrik extracts that cover the city (a state, a province, Mexico; cities that cross a
border take both) into `microDeck/data/osm`, reads them (two or three minutes for a state; what was read is
cached, so building the same city again takes seconds) and writes `release/sdcard/maps/<Name>/`. Atlanta
(18 km around downtown) is 11 MB: 31,000 searchable names. `--radius` makes it bigger or smaller;
`--buildings` adds building footprints at street zoom. US cities are in miles, the rest in kilometres.

Pack files (format in `shared/mapfmt.h`): `map.tdm` (six levels of vector tiles, each under 24 KB),
`names.dat` + `words.idx` (search), `info.txt`.

## Build and install

```
tools/pack.sh            # both halves -> release/sdcard/tinydeck/apps/Maps
~/Documents/esp32/tools/venv/bin/python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0
```

With Home on its home screen; that sends the app and every city pack in `release/sdcard/maps`. Then pick
**Maps** in Home's SD apps.

## How it works

- **The CYD draws** each frame whole into an 8-bit buffer (320 x 240, 77 KB, palette colours) and sends it
  to the panel through the palette in double-buffered DMA bands, so the panel never shows a half-drawn map.
  It holds the view, asks the Cardputer for the tiles it lacks, and draws a coarser tile in the place of
  one that hasn't come yet. Its tile cache uses what memory is left (about 55 KB).
  A tile that stops coming (a lost piece, a request overtaken by a newer one) is let go after a moment
  and asked for again, so it never holds memory for good.
- **The link has flow control**: the CYD tells the Cardputer how much it has read (`ML_ACK`), and tiles
  are never more than 8 KB ahead of it, so a frame being drawn can't overflow the CYD's serial buffer.
- **Zoom out stops** where the whole city just fills the CYD (zoom 10 for Atlanta).
- **Six levels** (tile zooms 9, 11, 13, 14, 15, 16), each drawn from its own zoom, so tiles are 256 px or
  more on screen and a view never pulls in much more than it shows.
- **The Cardputer** reads tiles for the CYD in its own task and sends them in 1 KB pieces over the 2 Mbaud
  link (a view's tiles take 50 to 200 ms), renders its overview from the same tiles, and searches the word
  index on the card.

| Folder | |
|---|---|
| `cardputer/` | ESP-IDF: the keys, the screens, the tile server (`main/pack.cpp`). Drivers from Notes / Home. |
| `cyd/` | PlatformIO / Arduino / LovyanGFX: the map, touch. |
| `shared/` | `mapfmt.h` (pack format), `maprender.h` (the renderer), `raster.h` (8-bit drawing), `maptext.h` + `mapfont_data.h` (fonts), `mapstyle.h` (palettes, line widths), `tilecache.h`, `mapsearch.h`, `maplink.h` (protocol), `cpui.h` (the Cardputer's screens). |
| `tools/mkmap.py` | OpenStreetMap -> city pack. |
| `tools/mkfonts.py` | Ubuntu Sans -> `shared/mapfont_data.h`. |
| `tools/host` | `./build.sh`, then `build/preview <pack> <map\|search\|cities\|hints\|night>` (both screens), `build/mapview <pack> <lat> <lon> <zoom> [night]` (the CYD anywhere, timed), `build/searchtest <pack> <query>...`, `build/linktest <pack> [KB]` (the tile traffic under the CYD's memory budget), `build/zoomtest <pack> [KB] [lost %] [cycles]` (zooming out and in over a link of real speed, with pieces lost). |

Map data © OpenStreetMap contributors (ODbL); the CYD shows the credit in its corner.
