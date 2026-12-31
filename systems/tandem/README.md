# Tandem

A small Linux-like desktop for the microDeck: windows, a taskbar, a bash shell with about 200 commands, users and
permissions, files, processes, one Wi-Fi connection for everything, and network tools (nmap, tcpdump, a packet viewer).
It is a system of its own. microDeck Home isn't changed by anything in this folder.

**Core 2** (top) is the computer: kernel, desktop, apps, Wi-Fi. **Core 1** (bottom) is its keyboard, card reader, sound,
GPS port and second screen. Starting an app starts a process; nothing is flashed or restarted. How and why:
[docs/DESIGN.md](docs/DESIGN.md).

> **Installing it, or working on it with Claude? Start with [INSTALL.md](INSTALL.md).** [CLAUDE.md](CLAUDE.md) has the rules everybody's Claude
> follows here, and [docs/APPSTORE.md](docs/APPSTORE.md) what the app store is to be.

> **Status, 31 December 2026:** runs on two decks. The newest here, X-Ray for Tandem and both screens' lights kept in step with their panels, is on
> one of them and still to be judged by eye.

The first start shows **the tour**: how the two halves work together, then the keys, tried out on the real ones. It's in Help and in
Settings, Keys whenever you want it again (or type `tour`).

## Apps

| | |
|---|---|
| Terminal | bash, pipes, jobs, `sudo`, `man`, Python, and `ssh` to other computers; as many windows as you like |
| Files | folders here and on the card (`/mnt/sd`): copy, move, rename, delete, new |
| Editor | text files and scripts, with undo, find and colours; Ctrl R runs a Python or shell script in a terminal under the text |
| Network | devices around you, their open ports, the air by channel, ping, trace, DNS, whois |
| Packets | live capture on `wlan0` or, listening only, on the air (`mon0`); filter, look inside, save `.pcap` for Wireshark |
| Maps | cities on the card, with no network: search, trails and camping, hikes, where you are. Drag, pinch, double tap |
| Academy | three thousand free courses from Wikibooks on the card, with their pictures and formulas; it remembers where you were in each |
| MicroAI | a chat with Google's Gemini, over Wi-Fi with a free key; the answers come as they're written, and your chats are kept |
| GPS | sky, position, compass, record a trip |
| Groove | beats, notes, effects, mixer, songs, and Beat Quest's lessons |
| Rally | eight stages against the clock, medals and your own ghost; the road on top, the chart and dials below |
| X-Ray | the deck seen from inside while it runs: a glass model, the link's frames, threads in orbit, memory as pictures, Wi-Fi as hills, a fractal made by both chips |
| Monitor | processors, memory, network, processes: pause or stop them |
| Settings | Wi-Fi, look, screens, sound, keys, time, account |
| Help | every key, drawn on a keyboard, and a short guide |

In the terminal an app's name opens it (`groove`, `files /mnt/sd`, `editor notes.txt`, `microai why is the sky blue`), and `open FILE` picks the app.
(`help` alone is bash's own: Opt H is the Help app.)

## Keys

Each modifier has one job, and every shortcut is one modifier and one key. Hold a modifier and Core 1's screen shows what
each key does. A modifier can also be tapped first, then the key.

| | |
|---|---|
| **Opt** | the system. A tap opens the menu: type a few letters, Enter |
| **Fn** | the orange marks, and moving while you type: `;` `,` `.` `/` are the arrows |
| **Ctrl** | the app: C X V copy, cut, paste; S save; Z undo; F find. In the terminal, Ctrl C stops |
| **Alt** | the open apps: hold it and press Enter for the next, let go to take it; Alt Del closes the one you're in, or the one you're on among the open ones; Alt 1 to 5 an app's pages |
| **Esc** | home, with every app left open. While you're typing, hold it (0.6 s; Settings, Keys changes that) |
| **Del** | back a page, and closes a menu; from an app's first page it goes home |
| **G0** | hold it for the power menu |

The ones worth learning: **Esc** goes home, **Alt Enter** switches, **Alt Del** closes. A program that wants Esc for itself, as `vi`
does, gets it from **Fn Esc**. There's one way to do each thing, so nothing is on two keys. With a finger: up from the bottom edge is home, down from the top the quick settings.

**Where nothing is being typed, the arrows need no Fn**: `;` up, `.` down, `,` left, `/` right, Enter opens, Del goes back.

**The dock** on the home screen: its first button is all the apps; Settings, Look, "Apps in the dock" changes the others. The arrows go
round it: past one end comes the other, and held they keep going.

**The screensaver**: after 30 seconds Core 2 shows the time and the last notifications on black, and Core 1's screen goes dark. Any key or
touch brings everything back, and does nothing else. After 10 minutes both are off. Settings, Screens changes both times. Maps following you,
GPS with a fix, a hike and a race keep it away.

**The time** is in 12 hours (Settings, Date and time has 24, and setting it by hand). Neither board has a clock with a battery of its own, but
both chips have one that runs on through restarts and Power off; the core that lost the time takes the other's. It stops when the battery is
empty or switched off: then Wi-Fi, a GPS fix or you set it.

**If fine stripes flicker** on Core 2: Settings, Screens, "Steady the picture". `cat /proc/panel` says how the panel is driven.

| Opt and | | Opt and | |
|---|---|---|---|
| T | Terminal | Del | close the window |
| F | Files | arrows | put it left, right, full, floating |
| E | Editor | 1 to 9 | that window |
| S | Settings | N | quick settings |
| M | Monitor | P | picture of both screens |
| H | Help | L | screens off |
| - = | sound | [ ] | light |
| C, V | copy, paste in the terminal, where Ctrl C stops a program | B | the bottom screen: the keys, or the app's own page (so far the Editor's terminal) |

Everything works with a finger on Core 2 as well.

## Try it without replacing Home

```sh
tools/pack.sh                # builds both cores -> release/sdcard/tinydeck/apps/Tandem
# with Home on its home screen:
../../esp32/tools/venv/bin/python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0
```

Then start **Tandem** from Home like any app. **A restart always goes back to Home** (hold G0, Restart). If one
core stops or crashes, the other follows it there after 12 seconds. Its files live in a
folder of Core 2's `storage` partition, which Deck Link also uses; that is never formatted if anything is in it.

**Since Maps, Core 2's image (3.3 MB with Python) no longer fits Home's 2 MB slot**, so `pack.sh` stops there. Installed for good it has 6 MB.

## Python

`python script.py` in the terminal runs a script, `python` alone gives a prompt. It's MicroPython 1.29 with a library written for
Tandem, made so that ordinary Python 3 scripts run as they are.

- **There**: files, `subprocess`, sockets and TLS, `requests`, `urllib`, `json`, `re`, `argparse`, `dataclasses`, `enum`, `datetime`, `csv`,
  `pathlib`, `hashlib`, `asyncio`, `logging`, and about sixty more: `help("modules")` lists them.
- **Your own**: modules beside the script are found, then those in `~/python`. Plain Python packages can be copied there. There's no pip, and
  what has parts in C (numpy, pandas) can't run.
- **This deck**: `import deck` has the speaker, battery, motion sensor, Wi-Fi scan, ping, notifications and opening apps; `deck.key()` waits
  for a key, `deck.picture()` shows what was drawn in a `framebuf` over the terminal's text.
- **From SnakeByte** (`esp32/`, the Python system this grew out of): `from snakebyte import *` has its console's toolbox (`scr`, `rgb`, `beep`,
  `ls`, `cat`, `mem`, `scan`, `wifi`, `joke`, `clear`), so scripts made for it need that one line more. `import network` works as on a board. An
  error at the prompt comes with what it means. **`learn`** is its course: 65 lessons with examples, questions and exercises that are checked.
- **Not the same**: no `match` statements or metaclasses of your own; threads run one after another (`asyncio` does take turns); 3 MB of memory
  at most. `man python` says it on the deck.

### In the Editor

**Ctrl R** (or the play button) saves the script and runs it in the terminal under the text; a new one is asked for its name first. While it runs
the keys are its own, for `input()` and Ctrl C, and afterwards the text's again. If it ends with an error, the cursor goes to the line, with what
the error means.

- **Alt 2** opens the terminal and takes the keys there, Alt 2 again puts it away, **Alt 1** goes back to the text; a tap does both. It's the same
  terminal as the app: any command works in it, and it goes on when it's hidden. Pull the edge between the two to make room.
- **Opt B** turns the bottom screen's page from the keys to the terminal, and back. The text then has all of the top screen, and Ctrl R and Alt 2
  use the terminal down there; Alt 2 and Alt 1 (or a tap on the text) say who has the keys. Each window starts with the terminal on top. The text
  size down there is its own (Ctrl - and =), and since it can't be touched, Fn `[` `]` scroll it.
- **Tab** completes a name: Python's words, what's in a module (`time.sl`), and what's written in the file. Several: they're shown; Tab goes
  through them, or tap one. Where there's nothing to complete it indents.
- After a colon the next line is indented, and Del takes a step back.

## SSH

`ssh name@laptop.local` gives the command line of a Linux, Mac or Windows computer: a full terminal, so `vim`, `htop` or `tmux` work there.
It's the command line only, not that computer's graphical screen. The other side needs an SSH server (Ubuntu: `sudo apt install openssh-server`;
Windows: the optional feature OpenSSH Server, and its service started).

- **Commands**: `ssh`, `scp`, `sftp`, `ssh-keygen` (ed25519), `ssh-copy-id`; each has a page in `man`. `~/.ssh/config` and `known_hosts` are OpenSSH's.
- **Signing in**: ed25519, ECDSA and RSA keys, with or without a passphrase, passwords, and questions (codes from a phone).
- **Not there**: `-J`, `-R`, `-D`, agents, X11, and the old kinds of key and cipher that are no longer safe.

## Install it for good

```sh
tools/install.sh core1       # each core by its own USB port, one at a time
tools/install.sh core2
tools/clean.sh core1         # then: clears what the old system left (its programs and settings)
tools/clean.sh core2
tools/restore.sh backup/core1-....bin     # back to exactly what was there
```

With `--from FOLDER` it installs ready-made images, a release from GitHub, and needs no ESP-IDF ([INSTALL.md](INSTALL.md)).

`install.sh` checks which board is connected, saves its whole flash to `backup/` (a few minutes), and asks before it writes.
Those backups hold Wi-Fi passwords: git ignores them, keep them to yourself. It won't touch a port another program is using.
Claude Buddy's service is one: it also types into Tandem's console if it finds this board, so stop it first and leave it off.

`clean.sh` lists the old settings by name and asks before it erases; they include saved games and keys for other services, not only
Home's. It never touches the SD card, Tandem's own files, or how Core 2's panel is tuned. A new version of Tandem goes on with
`tools/install.sh core2 --no-backup`: files and settings stay.

Installed, Core 2 has 6 MB for the system and 10 MB for files. (It was two slots of 3 MB until Python came; `install.sh` changes that, and the files stay.)

## Maps

The packs are the ones the older Maps app uses, in the card's `maps` folder, a folder for each city. Make more on a PC with
`apps/tinydeck-maps/tools/mkmap.py` (`--list` shows the cities); packs made since it learned about trails have those too. The data is
© OpenStreetMap contributors, and the map says so.

Arrows move, `=` `-` zoom, letters search, Space finds you, `[` trails, Tab cities, `\` day or night, Enter opens what's chosen, Del
clears it. With a GPS module on Core 1's Grove port it opens the city you're in, follows you and leaves a trail behind you. Walk
up to the start of a trail you've chosen and the hike begins.

## MicroAI

Needs Wi-Fi and a Gemini key, free from aistudio.google.com/apikey. The first start asks for it; or put it on the card, in
`microai/config.txt`, as a line `gemini_key = ...`. A key that's there for Cartwright (`cartwright/config.txt`) is used too. One typed in is
kept in `~/.config/microai/key`, for your account alone to read. What you ask goes to Google, who may use it to improve its products when the
key is a free one.

Just type, and Enter sends it; Shift Enter begins a new line. With nothing written, the arrows and Space move through the answer; while you
write, Fn with `;` `.` does. Enter stops an answer that's coming. Ctrl N a new chat, Ctrl O all of them, Ctrl R asks again, Ctrl C
copies the last answer. Hold a finger on a question to change it, on an answer to copy it or only its code.

It asks Gemini 3.8 Flash, or the one chosen in its settings. Each model has a daily limit of its own and is often busy, so then the next one is asked
(3.6 Flash, 3.5 Flash-Lite), and the app says which one it is. The chats are Markdown files in `microai/chats` on the card, the
same the older MicroAI wrote, so those can be opened and carried on.

## Academy

The courses are the pack the older Academy app uses, and it goes on using the same file for what you've read
(`academy_progress.txt`), so a card works in both. The pack is several GB: copy `data/academy/pack/academy` to the top of the card
with the card in the PC, never over USB (`apps/tinydeck-academy/README.md` says how it's made). Text by Wikibooks' contributors,
CC BY-SA 4.0; every lesson says so at its end.

*Learn* has the course you're in and a few good ones, *Subjects* goes from broad to narrow, *Finished* lists the courses that are
complete. Type anywhere there to search: words in any order. In a lesson: arrows and Space move, `,` `/` choose a link, Enter
follows it (or goes on at the end), `c` contents, `n` `p` next lesson and the one before, `=` `-` size of the text, `\` light or dark
paper, Del back. With a finger: drag, tap a link, tap a wide formula to see it full size, tap anywhere else for the bar. Going on to the
next lesson counts this one as read; in a course's list hold a lesson (or `m`) to change that.

## Rally

The first two stages are open; a bronze medal opens the next. `,` `/` steer, `A` or `;` is the gas, `S` or `.` brakes and reverses, `D`
is the handbrake. `W` changes the camera, `R` puts you back on the road (5 seconds), `M` gears by hand (`E` up, `Q` down), `T` steers by
tilting, Del pauses. Touch the screen and it shows buttons for all that a finger needs. Going to another app pauses it. Your best run
is kept as a ghost in `~/.config/rally`. `rally 3` or `rally pine` opens a stage. Settings, in the app: help from the car, sound,
pictures a second.

## Level

Lay the deck on something and the bubble goes to the side that's higher; everything turns green when it's level (within 0.3 degrees).
Stand it on any edge and it's a horizon with one angle. Core 1 shows the same as vials. Enter makes this way zero, and clears it
again (it's kept until you do: put it on something you know is level once, and the sensor's own error is gone). Space holds the reading.

## X-Ray

See inside the deck while it runs, on both screens. Everything shown is measured. Alt 1 to 6 or a tap on a name turns the page; Opt B
swaps the bottom screen's picture for the keys.

| | |
|---|---|
| Inside | the deck in glass. Drag or tilt to turn it, `,` `/` or a tap chooses a part, Enter or a second tap goes closer, Space takes it apart or puts it together. Parts shine as hard as they work, and the keys you press light up |
| Link | the frames between the cores, passing through the gap between the screens; Core 1's screen spells one out. Space fills the wire, `,` `/` which way, Enter spoils a frame: Core 1's check finds it and it's sent again |
| Threads | every thread in orbit round the processor it runs on, the busy ones closer, bigger and faster. `,` `/` or a tap chooses one |
| Memory | what's in memory as pixels, live. Enter finds the next picture in it and lines it up, `;` `.` or a drag moves, `,` `/` sets the width, Space another memory, `C` colours or bytes |
| Air | Wi-Fi around you, heard by Core 1's radio: hills over the 13 channels, a click for each frame (Space). `,` `/` or a tap stays on a channel. It only listens |
| Fractal | one picture made by three processors on two chips, each row in the colour of who made it. Tap to go in, drag, `=` `-`; Space dives by itself, Enter races one, two and three of them |

`xray memory` opens a page. Filling the wire upwards and Core 1's share of the fractal need this version on both cores.

## The first start

You're `deck`, without a password. Set one in Settings, Account; there you can also have the screens lock when they sleep. Join Wi-Fi once in
Settings: every app and command is online, now and after each start. The USB port of Core 2 is a serial console with a login.

## Build and test

ESP-IDF 5.5 in `~/esp/esp-idf`.

```sh
cardputer/build.sh ; cyd/build.sh            # the two firmwares
tools/host/tests.sh                          # about 10000 checks on the PC, a minute (MAPS=folder of packs for one with trails, ACADEMY=another course pack)
SAN=address,undefined tools/host/tests.sh    # the same with the address checker (or SAN=thread)
tools/host/go.sh ; tools/host/shots.sh       # plays scripts/*.txt, pictures of both screens in tools/host/out
tools/host/build/sim                         # the desktop in a window: Super is Opt, right Ctrl is Fn, F12 is G0
```

`tools/qemu` runs the real firmware in Espressif's emulator (`qemu-system-xtensa` from their `qemu` releases; its path in
`$QEMU`): `build.sh` makes the images, `emu.py` logs in, types, taps and takes pictures from Python, `trial.py` starts Tandem
from one of Home's slots. With `Emu(d, both=True)` Core 1's firmware is emulated as well.

## Folders

| | |
|---|---|
| `os/kernel` | processes, files, users, the shell and commands (from `systems/dark116`) |
| `os/net` | Wi-Fi, scanning, taking packets apart |
| `os/ui` | drawing, widgets, windows, the desktop |
| `os/apps` | the apps, a file each |
| `os/python` | the `python` command, and its library in `lib` |
| `os/ssh` | `ssh`, `scp`, `sftp`, `ssh-keygen`, `ssh-copy-id` |
| `third_party/libssh2` | the SSH protocol, made by `tools/mklibssh2.sh` |
| `third_party/micropython` | MicroPython as it's built in, made by `tools/mkpython.sh` (then `tools/mkpynames.sh`: the names the Editor completes) |
| `shared` | the link's protocol, Core 1's services, Groove's engine |
| `cardputer`, `cyd` | the firmware and drivers of Core 1 and Core 2 |

A new app is one file in `os/apps` with a `TANDEM_APP(...)` line: that puts it in the menu, gives it a command and a process.

## The network tools

Real, and for listening and scanning only: no deauthentication, no injection, no fake access points. `nmap` is Tandem's own,
with the usual options for the common scans, not a port of the original. Scan only networks you own or may test.
