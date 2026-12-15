# TinyDeck GPS

A quick check for a GPS module (tested with an ATGM336H GPS + BeiDou board) on the Cardputer ADV's
**Grove port**. The top screen (CYD-S3) shows a sky plot: every satellite where it is (north up, the
horizon the outer circle), bigger the stronger its signal, white when the fix uses it, with the fix and
UTC time beside it.

| Module | Cardputer Grove |
|---|---|
| TX | G1 or G2 (either: the app finds it) |
| RX | the other one (not used: the app only listens) |
| VCC | 5V |
| GND | GND |

It listens on G1 and G2 at 9600, 115200, 38400, 57600, 19200 and 4800 baud until checksummed NMEA comes
in, then shows:

- **Listening for the GPS**: nothing yet. Each pin says `silent` (no bytes: wiring or power) or
  `N bytes, no NMEA yet` (something's there, maybe at a baud it hasn't tried yet).
- **Working, no fix yet**: the module talks. Satellites in view and heard, the best signal, UTC time
  and the antenna's state (`OK` / `OPEN` / `SHORT`, from the ATGM336H's `$GPTXT`).
- **The fix**: latitude, longitude, altitude, speed, 2D/3D, satellites used, HDOP.

The bars at the bottom are every tracked satellite's signal (0-50 dB), white when the fix uses it;
the letter under each is the system (G GPS, B BeiDou, R GLONASS, E Galileo).

**Compass** (Tab on the Cardputer, a tap on the top screen). The Cardputer ADV has a gyro but no
magnetometer, so north comes from elsewhere and the gyro keeps it while you turn (`shared/compass.h`):
the GPS course whenever you move above 4 km/h with the deck facing the way you go, the sun (**S** with
the top of the deck pointed at it), or you (**N** while facing north). The gyro's turn is measured about
gravity, so any tilt works, and its bias is learnt whenever the deck lies still. The card shows the sun
and the start (the first fix), and says where they are from you ("behind left"); "good to" grows
with time and turning since north was set.

**More** (another Tab / tap): local time and date (Home's time zone and
daylight saving), where the sun is now and when it rises and sets at your spot, the trip (distance and top
speed), how far and which way from the first fix, the lowest and highest height seen, the Maidenhead grid
square, the time to the first fix, about how far off a fix may be (HDOP x 2.5 m), satellites used per system.

Keys: **Tab** the fix / compass / more / raw sentences, **N** facing north, **S** sun sight, **R** look for the module again, hold **G0** 2 s for Home. Every sentence
also goes to the USB console (`idf.py monitor`).

## Build

```sh
cardputer/build.sh            # build/gps.bin is the SD app's cardputer.bin
cd cyd && pio run -e cyd-s3   # .pio/build/cyd-s3/firmware.bin is the SD app's cyd-s3.bin
```

Then `home/tinydeck-home/tools/sdapps.py` packs it as `/tinydeck/apps/GPS/` (with an `info.txt`).
Don't `idf.py flash` it on its own over Home: that replaces Home's partition table.
