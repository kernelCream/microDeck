# Curbside

A parking game for the deck, with real car physics. The CYD on top shows the lot from above: asphalt,
paint, kerbs, lawns, trees and parked cars, with soft shadows. Your car's wheels turn, its body rocks on
its springs, and its brake and reverse lights glow. The Cardputer below is the car's own dash. It shows
the parking camera: a bird's-eye view round the car, with sensor arcs that turn green, then amber, then
red, and, in reverse, guide lines that bend as you turn the wheel. Beside it are the clock, the gear,
the steering wheel and the speed, and the parking sensors beep faster as you get closer.

Twenty levels, from a straight pull-in to parallel parking, garages, columns, a dead end, a back alley
in reverse and a valet's tight spot. Park inside the green bay, the right way round (the chevron shows
where the nose goes), and stand still for a second:

- one star: parked
- two stars: without touching a kerb or a cone
- three stars: and inside the par time, 80% or better (centred and straight)

Touching anything solid is a crash. Stars open the next levels and three more cars: Arden the saloon
(10 stars), Bramble the SUV (22) and Vela the coupe (36), each with its own size, steering lock and
power. Parallel gaps are measured from the car you drive.

## Keys

| | Key | |
|---|---|---|
| Driving | `X` | accelerator (a tap is a touch: the pedal goes down while you hold it) |
| | `Z` | brake |
| | `,` `.` | steer left / right (side by side; the wheel stays where you leave it while stopped, and comes back as you roll) |
| | Space | Drive / Reverse (stopped); `D` and `R` go straight to them |
| | Shift held | fine steering |
| | Del | start again; `` ` `` the levels |
| | `H` | horn; `M` sensor beeps on/off; `-` `=` volume |
| Levels | `;` `.` `,` `/` | move |
| | Enter | drive; Tab the car (Shift Tab back) |
| After a go | Enter | next level (or again); Del / `R` again; `` ` `` the levels |
| Anywhere | G0 held 2 s | TinyDeck Home |

## The physics

The Cardputer runs it at 480 Hz. The car is a rigid body on four tyres. Each tyre's force comes from
how it slides: across the wheel, a stiff, load-sensitive cornering force, so the car rolls where it
points at parking speeds and can let go at speed. Along the wheel come the drive, the brakes and rolling
resistance, all held inside a friction circle (wheelspin and skids leave marks). The weight shifts with
braking and cornering. The automatic gearbox has a torque converter, so the car creeps at idle, and
Auto Hold keeps it still once you've braked to a stop, until you press the accelerator. The steering
is Ackermann, so the inner wheel turns further. Collisions are impulses with friction. Kerbs stop the
tyres but not the body, and cones are light bodies of their own that get pushed, spun and knocked over.

## Building

```
tools/pack.sh      # both halves -> release/sdcard/tinydeck/apps/Curbside
~/Documents/esp32/tools/venv/bin/python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0
```

With Home on its home screen; then pick **Curbside** in Home's SD apps.

## PC tests (tools/host)

| | |
|---|---|
| `solve` | proves every level can be parked by every car (hybrid A* over the car's own geometry), writes `shared/pars.h` (the par times) and the paths it found |
| `drive [level] [car]` | an autopilot that drives the real physics along those paths with only the player's keys |
| `shot <level> [car] [menu\|ready\|parked\|crash\|0..1]` | the CYD's frame, drawn in two band sizes that must agree; `shot sheet` all twenty levels |
| `cpscreen menu\|play\|parked\|crashed <level>` | the Cardputer's screen |

Build each with `g++ -std=c++17 -O2 -I../../shared <test>.cpp ../../shared/*.cpp` (the ones they use).

| Folder | |
|---|---|
| `shared/` | `level.h` + `levels.cpp` (the cars, the twenty levels), `phys` (the physics), `game` (the rules), `scene` (the CYD's picture), `carart` (the cars' paint jobs), `dash` (the Cardputer's screen), `ui` + `font_data.h` (Ubuntu Sans, from `tools/mkfonts.py`), `pk.h` (the link), `pack` |
| `cardputer/` | ESP-IDF: keys, sound, saves (NVS), the game loop |
| `cyd/` | ESP-IDF: the panel's DMA band pipeline (from Suncoast) |
