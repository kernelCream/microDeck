# SnakeByte OS 🐍🤖

A pocket **Python learning OS** for the **M5Stack Cardputer ADV**, built on MicroPython.
Your guide is **Byte**, a small, sarcastic robot. It teaches you Python from your first
`print()` up to ciphers, hashing, networking and defensive security, and explains every error you hit.

![screens](docs/screens.png)

## What's inside

| Section | What it does |
|---|---|
| **Learn** | 16 chapters / 65 lessons. Each lesson mixes Byte's explanations, runnable examples (ENTER runs them inline, TAB opens them in the console), **console challenges** that are checked automatically, and quizzes. Chapters unlock as you progress. |
| **Console** | A real MicroPython REPL with syntax highlighting, multi-line blocks with auto-indent, history, **Tab autocomplete**, friendly error explanations, `input()` support, and **ESC to stop runaway code** (`while True:`). |
| **Arcade** | A cyber-security arcade. **Phish Hunter**: legit or scam? Emails, texts, links, calls, QR codes, USB drops, against the clock. **Firewall**: packets race at your server; block what the rules forbid (ports, LAN-only SSH, botnet IPs). **Log Hunter**: flag SQLi, XSS, path traversal, command injection, brute force and Log4Shell in a scrolling web log. **Net Heist**: 4 simulated pentest contracts in a fake terminal (`nmap`, `curl`, `wget`, `ftp`, `ssh`, `telnet`, `crack`, `sudo -l`). Stay in scope, capture the flag, read the fix. Plus **Cipher Vault** (12 mini-CTF levels you solve in the console) and **Output Oracle** (predict what code prints). |
| **Profile** | Level, rank (Noob → Cyber Sage), XP bar, stats and 24 badges. |
| **Settings** | 6 themes (unlocked by level), sound, volume, brightness (Cardputer and CYD separately), Wi-Fi at boot on/off, Wi-Fi setup (+ NTP clock), time zone, screen flip, colour swap, reset, exit to REPL. |

**Game loop:** XP comes from examples, challenges, quizzes, lessons, chapters, badges and the arcade. Each level-up plays a celebration and can unlock themes (Byte gets sunglasses at Lv10). Lessons earn 1–3 stars depending on hints and wrong answers, and solving challenges without hints builds a combo.

**Curriculum:** 1 Hello Python · 2 Variables · 3 Strings · 4 Decisions · 5 Loops · 6 Lists ·
7 Dicts & Sets · 8 Functions · 9 Errors & Files · 10 Objects · 11 Bits & Bytes · 12 Secret Codes ·
13 Hashes & Passwords · 14 Encoding & Data · 15 Networks · 16 Defender Mode.
The security chapters stress ethics throughout: only test systems you own or are authorised to test.

## Controls

| Key | Action |
|---|---|
| `;` `.` `,` `/` | up / down / left / right in menus (in the console use **Fn** + these) |
| `ENTER` | select / run |
| `` ` `` or `BS` | back in menus. **Fn+`** = ESC everywhere |
| `OPT` | ask Byte for help or a hint on any screen (2 hints in a challenge also reveal a solution) |
| `G0` (top button) | jump home. While code runs it stops the program |
| Console | `Tab` complete · `Fn+;`/`Fn+.` history · `Fn+[`/`Fn+]` scroll · `Ctrl+L` clear · `Ctrl+C` clear line · `ESC` stop/exit |

Console toolbox: `help()`, `clear()`, `beep(hz, ms)`, `sleep(s)`, `ls()`, `cat(f)`, `mem()`,
`scan()`, `wifi(ssid, pw)`, `joke()`, `xp()`, and `scr` for drawing on the screen:

```python
scr.fill(rgb(10, 10, 40)); scr.circle(120, 67, 40, rgb(255, 0, 200)); scr.show()
```

## Install

### Easiest: one .bin file
`release/SnakeByte-CardputerADV-v1.0.bin` contains MicroPython v1.29.0 with SnakeByte preinstalled.
Hold **G0** while plugging in USB, then flash it at address **0x0**:

```sh
esptool.py --chip esp32s3 --port /dev/ttyACM0 erase_flash
esptool.py --chip esp32s3 --port /dev/ttyACM0 --baud 921600 write_flash 0x0 release/SnakeByte-CardputerADV-v1.0.bin
```

You can also use the browser flasher at https://espressif.github.io/esptool-js/ (address 0x0) or M5Burner.
Erasing the chip wipes your save file. Rebuild the .bin with `tools/make_bin.sh`.

**With M5 Launcher:** copy the same .bin to the SD card (FAT32), open it in Launcher's SD browser and choose Install.
Launcher reads the partition table inside the .bin. It installs MicroPython as an app and copies the 1 MB `vfs` LittleFS
partition that holds SnakeByte. Leave about 3 MB of free flash in Launcher.
The image's flash layout: MicroPython at 0x10000 and the `vfs` LittleFS partition at 0x200000 (1 MB, about 800 KB free for your own files).

### Best: frozen firmware (most RAM, Wi-Fi and games together)
`tools/build_firmware.sh [save.json]` builds MicroPython with all of SnakeByte frozen into flash. It needs ESP-IDF v5.5.x in `~/esp/esp-idf`.
Frozen code runs from flash instead of RAM. The `CARDPUTER_ADV` board in `firmware/board/` also gives Python one fixed 160 KB heap, so it can never take the RAM Wi-Fi needs.
Pass a backed-up save file (`mpremote cp :snakebyte.json backup/`) to keep your progress. Then hold **G0** while plugging in USB and run `tools/flash_firmware.sh`.
With this firmware, don't use `tools/deploy.sh`: a `/pyos` folder on the device would override the frozen code.

### Step by step (keeps your progress when updating)

You need Python 3 on your PC:

```sh
pip install esptool mpremote
```

1. **Flash MicroPython (one time).** Put the Cardputer in download mode: hold **G0** while plugging in USB.
   ```sh
   tools/flash_micropython.sh          # PORT=/dev/ttyACM0 by default
   ```
   Then press the reset button.
2. **Install SnakeByte:**
   ```sh
   tools/deploy.sh                     # compiled .mpy (recommended)
   tools/deploy.sh --source            # plain .py if you want to hack on the OS
   ```
   This needs `tools/micropython/mpy-cross/build/mpy-cross`. Build it with `make -C tools/micropython/mpy-cross`.
   The bundled checkout is MicroPython v1.29.0, matching the firmware the flash script installs.
3. **Check the hardware (optional):** `mpremote run tools/hwtest.py` shows colour bars and an orientation marker, beeps, and echoes key presses.

Progress is saved to `/snakebyte.json` on the device, and redeploying keeps it.
To skip SnakeByte and get the plain REPL, hold **G0** for a moment *right after* power-on. Holding it *during* power-on enters flash mode instead.
You can also use Settings → Exit to REPL.

### If something looks off
- **Upside-down or shifted image:** Settings → Flip screen.
- **Red and blue swapped:** Settings → Swap red/blue.
- **No sound:** the ES8311 codec setup follows M5Stack's own driver, but I couldn't test it on real hardware. The OS runs fine without sound.
- **"WiFi Out of Memory" / Wi-Fi vs RAM:** the Cardputer ADV has no PSRAM, and MicroPython's heap grows into the system RAM Wi-Fi needs. With **Settings → Wi-Fi at boot** off (the default) the Wi-Fi driver is never loaded and games have the most RAM (measured: 50–90 KB free in every arcade game). Turn it on, or accept the "Restart" offer when Wi-Fi runs out of RAM, and Wi-Fi starts before the UI so it always gets its memory. Big games then run tight (about 10–25 KB free). Settings → About shows Python and system RAM. The full fix is building MicroPython with SnakeByte frozen into flash.
- **Battery icon missing:** the battery ADC pin (G10) is a best guess. The icon hides itself if the reading looks wrong.

## Second screen (CYD)

A CYD (ESP32-2432S028, 320x240) on the EXT header becomes a second screen with its own layouts:
the whole lesson step (no scrolling), twice the console scrollback with the full mission text,
Byte's help for every screen and game, your stats, and the clock. It also follows the Cardputer's
idle dimming. Its brightness has its own setting (Settings → CYD brightness).

| CYD | Cardputer ADV |
|-----|---------------|
| 5V  | 5V OUT |
| GND | GND |
| TXD | G4 (Cardputer RX) |
| RXD | G3 (Cardputer TX) |

The CYD runs the `cyd-p1` build of `~/Documents/cyd-mirror` (2 Mbaud, `A5 5A` packets). SnakeByte
draws the 320x240 picture in 16-row bands (10 KB of RAM, not 150 KB) and sends only the rows that
changed. Settings → Second screen turns it off. Code: `pyos/ext.py` (link, bands, protocol) and
`pyos/extviews.py` (what each screen shows). Test it in the simulator with
`SIM_EXT=1 tools/sim.sh sim/t_ext.txt`. Each shot also saves the CYD picture as `*_ext.png`.

## Develop on your PC (simulator)

The repo includes a MicroPython **unix build** with a simulated display and keyboard. Scripts drive the keys, and screenshots come out as PNGs:

```sh
tools/sim.sh sim/t_showcase.txt          # -> sim/out/*.png
cd sim/scratch && ../../tools/micropython/ports/unix/build-sim/micropython-sim ../test_lessons.py
```

`test_heist.py` plays all Net Heist missions through the terminal and checks each flag is captured.
`test_lessons.py` runs every lesson example in real MicroPython and checks that every challenge solution passes its own checker. It currently covers 125 steps with 0 problems.
Script commands: `type <text>`, `key ENTER UP C-c ...`, `wait <ms>`, `shot <name>`, `mem`, `quit`.

## Project layout

```
firmware/main.py            entry point (crash screen, REPL bypass)
firmware/pyos/
  hal.py                    Cardputer ADV drivers: ST7789 SPI, TCA8418 keyboard, ES8311 audio, stop-key breaker
  hal_sim.py                simulator backend (not deployed)
  gfx.py                    framebuffer, viper-accelerated bitmap fonts, primitives, dimming, icons
  ui.py                     screen stack, main loop, transitions, menus, dialogs, toasts, level-up
  engine.py                 Python runner: output capture, highlighter, toolbox, input()
  console.py                REPL screen + missions
  learn.py                  chapter map, lesson player, challenge checker
  lessons/chNN.py           the curriculum (plain data, easy to extend)
  arcade.py                 arcade menu, Output Oracle, Cipher Vault
  games/                    Phish Hunter, Firewall, Log Hunter, Net Heist (loaded only while playing)
  buddy.py                  Byte: procedural animated face + personality lines
  prof.py                   XP, levels, ranks, badges, save file
  ext.py extviews.py        CYD second screen: serial link, band renderer, per-screen layouts
  home.py profile.py settings.py theme.py sfx.py boot.py
tools/                      build / deploy / flash / sim / font generator / hwtest
```

### Adding a lesson

Lessons are tuples in `firmware/pyos/lessons/chNN.py`:

```python
('t',  "Explanation with `inline code`"),
('ex', "print('code')", "note under the example"),
('do', "Task text", "check expression", "hint", "solution"),   # check sees ns, src, out, res, err
('q',  "Question?", ("a", "b", "c"), 1, "why b is right"),
```

Check helpers: `has('x')`, `v('x')`, `fn('f')`, `call('f', args)`, `uses('for')`, `said('text')`, `isa('x', int)`, `ok`.
After adding a lesson, update the lesson count in `lessons/index.py`, then run `test_lessons.py`.
