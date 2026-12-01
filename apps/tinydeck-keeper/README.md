# TinyDeck Keeper

A cozy lighthouse-keeper game for the TinyDeck: the Cardputer ADV runs the game, the desk and the
sound; the CYD draws the voxel island, sea and sky. They talk over P1 at 2 Mbaud (`shared/keeper.h`).

## Build
- Cardputer: `cardputer/build.sh merged` -> `cardputer/release/TinyDeckKeeper-CardputerADV.bin` (write at 0x0)
- CYD: `cd cyd && ~/.pio-venv/bin/pio run -e cyd -t upload --upload-port /dev/ttyUSB0` (Cardputer unplugged)

## Status (2026-11-22)
- Done: island renderer, ships, beam; game clock, weather sim, lamp/oil/lens/clockwork duties,
  weather log + forecasts, fog signal, ships on four routes, supply boat every 4th day, shop, letters,
  standing, journal, soundscape, NVS save.
- Flashed: Cardputer (game). The CYD still has the old demo: flash the link firmware next.
- Next: test a full night on the hardware, balance, then extras (fishing, garden, photo mode, the cat).
