# Tandem: the design

A small Linux-like desktop for the microDeck, built as one system instead of a launcher that swaps firmwares.

## The two cores

| | Core 2 (top, CYD-S3) | Core 1 (bottom, Cardputer ADV) |
|---|---|---|
| Is | **the computer** | **the I/O controller** |
| Because | 8 MB PSRAM, 16 MB flash, the big touch screen | the keyboard, card, speaker, Grove, IMU, battery; no PSRAM |
| Runs | the kernel, processes, desktop, every app, Wi-Fi | drivers behind a small protocol, Groove's sound engine, the monitor radio |
| Radio | `wlan0`, the one connection everything shares | `mon0`, listen-only: sniffing never drops the connection |

One firmware a core. Starting an app starts a process; nothing is flashed, nothing restarts.
The link is 5 Mbaud (~450 KB/s): keys, status, files (RPC), Core 1's screen (changed runs only), sound, captured packets.

## Kernel (`os/kernel`)

dark116's kernel, moved to Core 2: processes with pids, signals, fd tables, pipes, users, permissions, `/proc`, `/dev`,
`/sys`, a bash-compatible shell and ~190 commands. New here: a controlling terminal per process (`/dev/pts/N`), so
there can be any number of terminal windows; apps with windows are processes too (`ps`, `kill`, `top` see them).

Process stacks are in PSRAM. That needs code to run from PSRAM as well (`CONFIG_SPIRAM_XIP_FROM_PSRAM`): ESP-IDF then
leaves the cache on while flash is written, so saving a file neither crashes such a stack nor stops the desktop.

Files: the root is LittleFS in Core 2's flash; `/.fsmeta` holds owners and permissions, written up to 2 s after a change
(`sync`, restarting and switching off write it at once). `/mnt/sd` is Core 1's card, over the link.

## Desktop (`os/ui`)

- `gfx`    drawing into 16-bit surfaces: antialiased text and icons, blends. No library.
- `ui`     the toolkit. A window is one function, `view(ui)`, run once for an event and once to draw. Every widget takes
           fingers and keys the same way, because the toolkit does it, not the app.
- `wm`     windows, each with its own surface and process; the shell (panel, menu, switcher, quick settings) and compositor.
- Every app is a command too, and `open` picks one for a file. A window belongs to the desktop's user, so only that user and
  root can open one from a shell.
- `wall`   the wallpapers: six pictures painted by `tools/art/walls.py`, kept as JPEG (`jpeg`, 100 KB together), and one worked out from the
           accent; each also blurred, once, for the "glass" the dock, menu and switcher lie on. White ink on them, day and night.
- `tile`   the apps' icons in colour (`tools/art/icons.py`, SVG, at 40, 32, 24 and 18 pixels). `tools/mkart.py` makes `art.cpp` of both.
- `tour`   the first start's tour. Each step waits for the real key or swipe; nothing it asks for happens for real.
- **The look.** The user asked for more life than the first, grey version had: an app has a coloured tile and keeps that colour in
  lists; the desktop has a picture; what the keys are on is lit softly (a hard white plate was too much for them); what you press is calm until it's selected. Still no rings and no pills.
- App threads never change the shell's state: they set `s_ask` or `s_came`, and the shell does it (`SAN=thread` keeps an eye on that).
- Core 1's screen is the second display: the app's own panel, or its shortcuts. Hold a modifier: a picture of the keyboard
  with what each key does now.
- Opt B turns that screen's page: the shortcuts, or something of the app's (`App::has_page()` says there is one, `turn_page()` does it, `lower()` draws it
  while it's there). The Editor puts its terminal there. While it's up, holding Fn or Ctrl doesn't cover it with the keyboard's picture.

- Asking for an app that's open brings it up, Terminal and Files too: another copy is only made by Opt T, by a file or folder, or from a shell.

## A still picture

The panel is refreshed sideways, column by column, so whatever is wrong with it shows as vertical lines. Three things did that:

- Every status message sent the whole picture again, twice switching the register that also says which way it's refreshed (36h). Now
  only the box round what changed is sent, a still screen gets nothing at all, and that register is set once.
- Gradients were dithered with an ordered 4 x 4 pattern: lit columns next to dark ones, on a panel that turns its polarity over line by
  line. That shimmers. Now it's blue noise (`NOISE`, `tools/art/noise.py`), which has no columns.
- The check for 80 MHz let a bad pixel in a hundred through. Now 6144 pixels have to come back as well as they do at 40.

Reported again on 2026-12-30 (faint vertical lines wandering from left to right, most on dark pictures, and Core 1's screen flickering). Taken
to be the lights, and not yet confirmed on the screens:

- Core 2's light pulsed at 12 kHz beside some 26,000 rows a second, so rows met different parts of a pulse, in a pattern that wanders. Now it's one
  pulse a row. The refresh went from 80 to about 100 a second (B1h).
- Measured only at the start, that was soon wrong: the panel's clock slows by up to 2 % as it gets warm (9585 to 9820 us), and one measurement in 21
  was 25 % out. Since 2026-12-31 `follow_refresh` measures it every second and the light follows, within 0.04 % on the board. `panel` says both.
- Core 1's light pulsed 256 times a second beside 60 refreshes, which beats 16 times a second. It's to be three times the refresh, but one row number
  read while it changes spoiled the measurement: 269 or 271 a second where 264.5 was right, beating 4 to 7 times a second. Since 2026-12-31 two
  readings have to agree and `lcd::follow` keeps measuring; against the panel the pulse moves by about a twentieth of itself a second. The refresh
  is 109 a second (C6h). This panel answers 45h with where it was when it was asked the time before.
- `panel` on the console changes these while you look: `panel light 12000` and `panel rate 0x1b` are how it was, `panel lower 15 256` the same for Core 1 (`panel lower 1 0` is how it is).

What's left depends on the panel's middle voltage (VCOM, C7h), which differs from one to the next: Settings, Screens, "Steady the picture".

## Keys: one modifier, one job

The keys take 160 gf, are pressed with two thumbs, and have no diodes (checked on M5Stack's drawing of the ADV,
v1.0 of 2025-06-20, sheet 2: 56 bare switches): with three down, a fourth can read as pressed.
Counted from the matrix: no two-key chord can do that; Ctrl+Shift, Fn+Shift, Opt+Shift (+ a key) do for 12 keys of 54.
So **every shortcut is one modifier and one key**, and a modifier can be tapped first instead of held.

| | |
|---|---|
| `Fn` | what's printed in orange, and moving: arrows, Esc for the app itself, Del; the keys round the arrows go further (Home, End, PgUp, PgDn) |
| `Ctrl` | the app: save, find, copy... In a terminal, control characters |
| `Opt` | the system: a tap opens the menu; T terminal, F files, arrows snap |
| `Alt` | the open apps: Alt Enter switches (letting go of Alt takes one), Alt Del closes, in the app and in the switcher; Alt 1-9 an app's tabs |
| `Esc` | home; held while something is typed |
| `Del` | back; on an app's first page, home |

Switching and closing use the big keys at the right (Enter, Del): the left thumb holds, the right one presses. The user
wants **one key for one thing**: no second shortcut for what another already does.

**Esc** shares its key with `` ` ``. Where nothing is typed it's home at once. In a text field, the terminal or an editor the character
comes when it's let go, or as soon as another key goes down, so fast typing never loses or swaps one; after 0.6 s it's home instead,
with a bar that fills on the way. On screen the key is always called Esc.

**Arrows need no Fn unless you're typing.** Where there's no text cursor, `; , . /` are arrows and Del goes back (`Ui::back()`), and home
once there's nothing to go back to.

## Maps (`os/apps/app_maps.cpp`, `maps_draw.cpp`, `maps/`)

- Written for Tandem; only the packs' format is the older app's (`maps/format.h`), so the cards people have go on working.
- Three processes: the window; `maps-draw`, which draws a picture 64 pixels bigger all round than the window; `maps-find`, which reads the
  card for searches, trails and cities. The window only moves the picture about (or stretches it on the way to another zoom), so a finger
  never waits for the card. When the picture is about to run out, another is asked for, centred where the glide will end.
- Tiles are kept in PSRAM, one block each, up to 2 MB, and given back when other apps need the room. A missing one is stood in for by a
  coarser one until it's read.
- Two pictures (600 KB) and the tiles make it the hungriest app: with little free it still works, reading the card more.
- Doubles are done in software on this chip: they place a tile or the view, never a point.

## MicroAI (`os/apps/app_microai.cpp`, `microai_*.cpp`, `microai/`)

- Written for Tandem; only the form of the saved chats is the older app's. Three processes: the window; `microai-files`, which reads and writes the
  chats and the key; and for each question a `microai-ask`, which is killed to stop it.
- `net::fetch` (`os/net/fetch.h`) is the way out to the web for apps: the code `curl` uses, with the certificate checked.
- Gemini is asked by the interface it shares with OpenAI's, as Cartwright does, and the models are the same three. Measured on 2026-12-29: 3.8 and 3.6
  Flash often take 3 to 20 s only to say they're busy, or say nothing for a minute. So one that was busy isn't asked first for the next five
  minutes, and silence counts as busy after 20 s (45 and 90 s when it may think longer). Once there's text, the model isn't changed.
- An answer is laid out again with every piece that comes, but only from its last block but one on: a line still coming can turn out to belong to the
  one before (the dashes under a table's head). The checks compare that with laying it out at once, at every length.
- A question goes to the top of the page and the answer grows below it: nothing you're reading moves. Whoever scrolls to the end stays there.
- What isn't in the fonts becomes something that is (`Doc::put`), emoji are left out, and the model is told not to write LaTeX. With this app the
  text fonts got the rest of Latin, Greek, Cyrillic, arrows and signs for sums (what Ubuntu Sans lacks is DejaVu's), and an italic.
- `Ui::area` came with it: a box for several lines, which doesn't count as typing while it's empty, so the arrows go on moving the page.
- Checks: `tools/host/tests.sh microai`, against `gemini_fake.py`. The real one: `KEY=file GEMINI=https://generativelanguage.googleapis.com/v1beta/openai
  tools/host/go.sh microai-real`.

## Academy (`os/apps/app_academy.cpp`, `academy_*.cpp`, `academy/`)

- Written for Tandem; only the pack's format and the progress file are the older app's. The old one kept the lesson on one chip and drew it
  on the other, in parts of 8 KB; here a lesson is one page, however long (the longest is 1.7 MB).
- Two processes: the window, and `academy-read`, which alone reads the card: catalogue, lessons, pictures, searches, progress. What's asked
  for carries a number; when a newer one is asked for, the older stops where it is. The page you're on stays until the next is ready.
- A lesson's text stays as it lies in the pack. Each line is a `Block` of which only the height is kept; the dozen on the screen are laid out
  when they're drawn (`Lesson::lay`), by the same code that measured them.
- A table whose columns can't hold their longest words becomes cards: a row's cells below each other, each with its column's name.
- The type is Noto Serif in three sizes, baked with FreeType's hinting (`tools/mkbookfonts.py`, 127 KB): sharper at this size than drawing
  outlines on the chip, and smaller than the outlines were. At the middle size an x is as high as in the packs' formulas.
- Pictures are kept unpacked, the last 900 KB of them; one not there yet is a pale box of the right size, so nothing jumps.
- The place in a lesson is kept as a byte of its text, so another size of text or width of window doesn't lose it.
- The finished courses are found by reading all 3,000 records, a dozen at a time when there's nothing else to do, then kept in `~/.cache`.
- `Ui::flow` came with it: a list whose rows have different heights, some of them only to be read.

## Rally (`os/apps/app_rally.cpp`, `rally_*.cpp`, `rally/`)

- The stages, the car's physics and the renderer come from the older game; the race, sound, screens and controls were written for Tandem.
- Four threads: the window; `rally-car`, the physics at 500 steps a second (when there isn't time for all of them the race slows down, it
  never jumps); `rally-sound`, which keeps at most 55 ms ahead of the ear; `rally-draw`, half of each picture.
- A picture is cut into bands 12 rows high. The window's thread and `rally-draw`, one on each processor, take the next band until there
  are none, each into a small buffer in the chip's own memory (`port::fast_alloc`), then copy it to the window's.
- 27 to 33 pictures a second, measured with the robot driving on all four kinds of land. It began at 9. What made the difference:
  a full-screen window goes from its own surface straight to the panel (`disp::show`), with no compositor in between; depth, pixels and
  the land's vertices are in the chip's own memory; the ground under the wheels is remembered on a half-metre grid; what passes the
  camera is cut once a picture, not once a band; and the chip's own instructions for 1/x, roots and rounding (`rally/fast.h`), because
  the compiler calls a library for those.
- `wm::keys_held` tells an app which keys are down at this moment, and that it has lost them, which is when a game pauses.
  `App::covers` says the app paints its whole window, `App::lower_every` how often Core 1's screen is worth redrawing.
- There's one stage in memory, so one Rally at a time: a second waits for the first to have gone.
- No floating point in what runs before `main` (a global worked out with floats): the chip hasn't switched it on yet and restarts for
  ever. The PC doesn't notice; `tools/qemu` does. Start new firmware there before it goes on a deck.
- `tools/host/rally_bot.h` is a robot that drives any stage. It set the medal times and it drives the tests.

## X-Ray (`os/apps/app_xray.cpp`, `xray_*.cpp`, `xray/xr.h`)

- Written for Tandem; from the older app come the idea and the explaining. Its Pixels page has no place here, as Core 2 draws everything, and
  Core 1's firmware has no Bluetooth. Memory, Threads and Fractal are new.
- A page is made when it's turned to and gone when it's left, with its radio, sensor or threads. Pictures are drawn in strips 24 rows high in
  the chip's own memory (`Page::paint`), then copied to the window.
- Link reads `c1::watch` / `c1::passed`: the last 128 frames either way, noted only while somebody looks. The lanes line up over the real gap
  (6.5 mm to the left, 20 mm apart). Not every frame is drawn, or there'd be no telling them apart. `c1::spoil_next` turns one bit of the next
  request after its check was worked out: what follows is the link's own mending, not a show.
- `OP_TEST` answers with as many bytes as asked for, `OP_FRACTAL` with a piece of a picture. Core 1 does that in the thread that reads the
  wire, so a piece is at most 60,000 rounds. An older Core 1 says -ENOSYS, and the page says to update it.
- `shared/fractal.h` counts in whole numbers (4.28), so both chips get the same pixels, and it goes about a million times deep.
- `port::memory_map` is asked for once by main: looking up where addresses lead stops the cache, and an app's stack is in PSRAM.
- Find takes a stretch for a picture when a row looks like the row before it, for one of nine widths. The column with the hardest edge is
  where a row begins. Bytes are shown only as colours and counts, never as text.
- Checks: `tools/host/tests.sh xray`, `go.sh xray xray2 xray3 xray4 xray5`; pages were opened on the real firmware in `tools/qemu`.

## Level (`os/apps/app_level.cpp`, `level/level.h`)

- Core 1's motion sensor, 50 readings a second over the link; Core 1's firmware has nothing of the app in it.
- The sensor's axes: x to the left, y towards you, z up. So the raised side reads negative. (Home's Level had the far and near side the
  wrong way round; that was found and fixed on the desktop computer and lost again in a merge.)
- On the PC, `lay x y z` in a script (or `host::lay`) holds the deck any way, in mg.

## Python (`os/python`, `third_party/micropython`)

- MicroPython 1.29. `tools/mkpython.sh` makes `third_party/micropython` from its sources (`esp32/tools/micropython`), `os/python/tandem.patch` and
  the library in `os/python/lib`, which is built in as bytecode. Run it after changing any of them; don't edit the copy.
- `python.cpp` is Tandem's side (files, programs, sockets, the command), `modtandem.c` MicroPython's, `bridge.h` what they say to each other:
  C only, numbers and buffers, no exception crosses it.
- Every `python` is a process like any other with an interpreter of its own (`py_state`, a pointer per thread), so several run at once. Its memory
  comes from PSRAM in pieces as it grows, up to 3 MB and never the last 700 KB, and all of it goes back at the end however it ends.
- The patch is for what scripts count on: dicts in order, a sort that keeps equals in order, `[*a, *b]`, `{**a}`, `/` in parameters, slices with steps,
  `__init_subclass__`, CPython's names and texts for errors, `Ctrl C` anywhere.
- `re` is ours (`pyre.cpp`): Python's syntax and its answers, looking for Ctrl C while it works.
- What's written to a file shows as soon as the script looks at files or starts a program, since scripts count on CPython closing files by itself.
- The test for it is CPython: `tools/host/python/*.py` run in both, and must print the same.

- A program can put a picture over its terminal (`os::tty_picture`, `TtyDev::picture`): RGB565 of any size, fitted by the window. It goes when the
  program does. `deck.picture`, `snakebyte.scr`.
- How a script ended is left on its terminal (`TtyDev::trouble`: file, line, error, and what that means from `py_explain`). The Editor reads it; nothing
  is parsed from the output.

## The terminal as a part (`os/ui/termview.h`), and the Editor's

- `TermView` is all of the terminal: shell, screen, scrollback, copying, touch. The Terminal app is one that fills its window; the Editor has one under
  the text. Nothing about terminals belongs in either app.
- `App::terminal` says a program in a terminal has the keys: Opt C and V go there, since Ctrl C and V are the program's.
- The shell tells when it's at its prompt (`TtyDev::prompting`, `prompts`, `status`). Run waits for that, types the command as a person would (so it's in the
  history too), and knows by the next prompt that the script has ended. If something else runs in there, nothing is typed.
- The shell starts when the terminal is first shown, and ends with the window. Hidden, it goes on.
- In a window too low for both parts, the one with the keys is there alone. A picture gets all the room.

## SSH (`os/ssh`, `third_party/libssh2`)

- The protocol is libssh2 at a fixed commit of December 2026, not release 1.11.1, which has known holes. `tools/mklibssh2.sh` makes the copy and puts
  `os/ssh/libssh2.patch` on it: ed25519 and X25519 with Monocypher (mbedTLS has neither for this) and RSA keys in OpenSSH's format. Don't edit the copy.
- `ssh_files.cpp` is `~/.ssh` (config, known_hosts, keys), `ssh_conn.cpp` connecting, the host's key and signing in, `cmd_*.cpp` the commands.
- The session never blocks: every wait goes through `Conn::run` or `pause`, so Ctrl C and closing the window always work.
- A host's key is looked up before anything secret is sent. If it changed, ssh stops; told to go on, it won't offer a password.
- The host's key kinds already known for it are asked for first, so that it shows the one that can be compared.
- What the other side says before the shell starts (greeting, questions) loses its control characters. File names with a `/` in them are left out by `scp`.
- mbedTLS is built with its locks (`MBEDTLS_THREADING`), as ssh, curl and python use it side by side. The PC build has the same defines: they change the
  size of its structures.
- Espressif's AES-GCM takes every piece it's given for whole blocks, and SSH's first piece is 12 bytes: the patch uses mbedTLS's own GCM, with the
  chip's AES under it. Neither the PC nor the emulator shows this: after touching ciphers, try each with `ssh -c` on the deck.
- Tests: `tools/host/tests.sh ssh` starts OpenSSH servers of its own on 127.0.0.1, with their own keys and home folder (never test `ssh-copy-id`
  against a real account: it writes there). `PARAMIKO=folder` with that Python module adds the ones that ask for passwords and codes.
  Windows' server hasn't been tried.

## The firmwares

| | Core 2 (`cyd`) | Core 1 (`cardputer`) |
|---|---|---|
| Installed | 6 MB for the system, 10 MB LittleFS | two 2 MB slots |
| Tried from Home | Home's 2 MB slot, a folder in its `storage` | Home's slot |
| Memory at rest | 0.9 of 6.6 MB of PSRAM; an app takes about 0.4 | about 240 KB free, before screen, card and radio; Groove takes 98 |

Measured in the emulator, which has no screen, card or radio for Core 1 (240 is its 286 KB less the 42 KB of memory those
drivers have for themselves). On the deck, with screen and card running and the radio
off, Core 1 has 203 KB free, and Core 2 uses 1.0 MB at rest.

Measured on the deck: the card reads 320 KB/s and writes 170; Core 2's flash reads 1.4 MB/s and writes 55 KB/s, so big files
belong on the card. A restart takes about 6 s.

- The link's interrupt is on processor 1, away from the radio's. Before a restart the link is silenced.
- Core 1 holds its pins through deep sleep, and lets go of them first thing: `gpio_force_unhold_all()`.
- Core 1's panel must be reset with its select line high. Switched on, that pin starts low, and the panel slept through its setup;
  `esp_restart()` only restarts the processor and leaves the pin high, so a restart always "repaired" it. Core 1 now reads back what the
  panel says of itself (register 0x0A, 9c is on), at the start and every second, sets it up again if it's off, and tells Core 2 (`dmesg`).
- Core 2's wires can't wake it from deep sleep, so "off" is a light sleep until Core 1 talks; Core 1's G0 wakes both.
- Started from a Home slot, both cores set the next start back to Home first, before anything can go wrong;
  a core that hasn't heard the other for 12 s restarts too, so they're never in two different systems.
- `storage` is shared with Deck Link, built for names of 64 characters: a new one is made with that limit, and one with
  anything in it is never formatted.

## Network

`net::` owns the radio. Saved networks live in `/etc/NetworkManager/system-connections`; it joins the best one in range, by
itself, and again when it drops. Settings, `nmcli` and every app use the same one; an app only ever opens sockets.

## Security tools: what's real

Real: TCP connect and SYN scans (raw sockets), ARP and ping discovery, UDP probes, service banners, TLS certificates,
packet capture on `wlan0` (Ethernet) and `mon0` (802.11 with radiotap) into `.pcap` files Wireshark opens.
On purpose, listening and scanning only: no deauthentication, no injection, no fake access points. Scan what you own.
