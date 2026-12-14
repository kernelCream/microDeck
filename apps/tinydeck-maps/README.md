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
| | Space | where you are (the GPS): the map goes there and follows you |
| | `[` | trails near you (or near the map's centre, when it isn't following you) |
| | `]` twice | end the hike |
| Trails | `;` `.`, Tab | pick; trails / camping |
| | Enter | its card (the CYD shows it, the line on the map); Enter again: start the hike |
| | `` ` `` | back |
| Search | type | the places, streets and neighbourhoods matching, nearest and most important first |
| | `;` `.` or Tab | pick: the CYD flies to each one, with a pin |
| | Enter | go there |
| | `` ` `` | back where you were |
| Cities | `;` `.`, Enter | pick, open |
| Anywhere | G0 held 2 s | TinyDeck Home (the view is kept: the city opens where you left it) |

On the CYD: drag to move (it glides on when let go), double-tap to zoom in there, hold to zoom out.

## Where you are (GPS)

A GPS module on the Cardputer's Grove port (its TX on G1 or G2, any usual baud rate: the app finds it, as the
GPS app does) puts you on the map. The first fix opens the city you're in, when the card has it, and the
map follows you. On the CYD: a blue dot, a light circle it's sure within (HDOP x the module's 2.5 m), a
beam the way you're going while you move, and the way you came. The locate button (right, under the zoom)
goes to you and follows; tapped again, it zooms in to the street; moving the map by hand stops following.
With a pin (a search result, a long press), the top of the CYD and the Cardputer say how far it is and
which way. The Cardputer shows GPS and the satellites in use by the clock, you on its overview, and while
the map follows you: how sure the fix is, your speed and heading.

## Trails, hikes and camping

Every pack has its trails and camps: the waymarked hiking routes, the named paths that are trails (a
park's loop, a greenway, the BeltLine) and the campgrounds, from OpenStreetMap. On the map they're dashed
lines with a green marker where each starts (an orange one with a tent for a camp); tap one, or the trails
button on the left, or `[` below. The list has a tab for trails and one for camping, nearest first: near
you while the map follows you, else near the map's centre (move the map somewhere, open the list: its
trails). It holds the 240 nearest, 12 at a time (**More trails, farther** at the bottom; below, keep going
down the list). A
trail's card says how long it is (a loop or one way), about how long it takes, how hard (OSM's rating where
it has one), what it's like underfoot, where it is and how far from you; the map shows its line. **Start
hike**, or just walk up to its start (or the far end of one that isn't a loop) at walking pace: the hike
starts by itself. Then the top of the CYD shows how far along you are and what's left; tap it for every
number (walked, time, moving time, pace, speed, height, climbed, calories) and to end it or pick another
trail. You're done when you reach the end: a summary of the hike. A hike survives a trip to Home.

How it follows you (`shared/hike.h`): the GPS's wander is smoothed out; you're placed on the nearest bit of
the trail near where you were (so a loop's end doesn't count as its start, and a path walked out and back
counts the way you're going), elsewhere on it only when five fixes running put you right on it; off it by
more than 45 m and the card says so. Distance counts only while the GPS says you're moving.
`tools/host/build/hiketest <pack>` walks made-up hikes along a pack's trails and checks it all.

## Making a city

```
~/Documents/esp32/tools/venv/bin/python tools/mkmap.py atlanta          # a city from the list
~/Documents/esp32/tools/venv/bin/python tools/mkmap.py --list           # the list (65 cities)
~/Documents/esp32/tools/venv/bin/python tools/mkmap.py --name Asheville --center 35.595,-82.551 --radius 12
~/Documents/esp32/tools/venv/bin/python tools/mkmap.py georgia          # a whole state (242 MB, about 4 minutes)
```

A whole state (`--region us/georgia --name Georgia --center <where it opens>` for others) reads only its
own Geofabrik extract and adds two coarser levels (tile zooms 7 and 8), so the CYD can zoom out until the
whole state fits; out there it shows only highways, rivers and the big lakes, and main roads come in at
zoom 8. Search keeps every town's stretch of a street (each town's Main St). Tiles are made in parallel
(`--jobs`, 8 by default).

It downloads the Geofabrik extracts that cover the city (a state, a province, Mexico; cities that cross a
border take both) into `microDeck/data/osm`, reads them (two or three minutes for a state; what was read is
cached, so building the same city again takes seconds) and writes `release/sdcard/maps/<Name>/`. Atlanta
(18 km around downtown) is 11 MB: 31,000 searchable names. `--radius` makes it bigger or smaller;
`--buildings` adds building footprints at street zoom. US cities are in miles, the rest in kilometres.

Pack files (format in `shared/mapfmt.h`): `map.tdm` (six levels of vector tiles, each under 24 KB),
`names.dat` + `words.idx` (search), `trails.dat` (the trails and camps: `shared/maptrails.h`), `info.txt`.
A pack made before trails came works as before, without them (build it again to have them).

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
| `shared/` | `mapfmt.h` (pack format), `maprender.h` (the renderer), `raster.h` (8-bit drawing), `maptext.h` + `mapfont_data.h` (fonts), `mapstyle.h` (palettes, line widths), `tilecache.h`, `mapsearch.h`, `maptrails.h` (trails.dat), `hike.h` (following a hike), `maplink.h` (protocol), `cpui.h` (the Cardputer's screens), `mapui.h` (the CYD's touch screens). |
| `tools/mkmap.py` | OpenStreetMap -> city pack. |
| `tools/mkfonts.py` | Ubuntu Sans -> `shared/mapfont_data.h`. |
| `tools/host` | `./build.sh`, then `build/preview <pack> <map\|search\|cities\|hints\|night>` (both screens), `build/mapview <pack> <lat> <lon> <zoom> [night]` (the CYD anywhere, timed), `build/searchtest <pack> <query>...`, `build/linktest <pack> [KB]` (the tile traffic under the CYD's memory budget), `build/zoomtest <pack> [KB] [lost %] [cycles]` (zooming out and in over a link of real speed, with pieces lost). |

Map data © OpenStreetMap contributors (ODbL); the CYD shows the credit in its corner.
