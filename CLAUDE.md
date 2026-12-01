# microDeck

Everything for the dual-screen deck (Cardputer ADV at the bottom + CYD on top, linked over UART).
See README.md for the layout, the app list and the build/flash notes.

- Work inside this folder. New projects go in `apps/` (SD apps) or `systems/` (standalone firmware),
  following the `cardputer/`, `cyd/`, `shared/` layout of the existing apps.
- Everything lives in here now; the old `~/Documents/tinydeck-*` symlinks are gone (only `~/Documents/esp32`
  and `~/Documents/dark116` remain). Use microDeck paths in scripts and builds.
- ESP-IDF is at `~/esp/esp-idf` (outside this folder); Python tools use `esp32/tools/venv/bin/python`.
- Cardputer is `/dev/ttyACM0`; the CYD is `/dev/ttyUSB0` and needs the Cardputer unplugged (shared 5 V).
- Test screens on the PC (each project's `tools/host`) before asking for a cable swap.
- Look: clean Apple/Google style, grayscale until selected, no rings or pills. Keep the CYD snappy,
  without tearing.
- Original games only: own names, maps and art.
