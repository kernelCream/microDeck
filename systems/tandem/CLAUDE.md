# Tandem: rules for every Claude that works here

More than one person works on Tandem, each with their own Claude. These rules keep it one system. Installing: [INSTALL.md](INSTALL.md). How things
work and why: [docs/DESIGN.md](docs/DESIGN.md); read its section before changing a part. The app store: [docs/APPSTORE.md](docs/APPSTORE.md).

## With the person's deck

- Ask which core is plugged in, one at a time. `tools/install.sh` checks it; don't flash around it. Never use `erase_flash`.
- The first install on a board makes a backup. Never skip that one.
- Never format or clear the SD card. `tools/clean.sh` erases old settings: only after a clear yes.
- Never commit `backup/`, keys, Wi-Fi names or passwords, tokens. **This repository is public.** Look through `git diff --staged` before each commit.
- Say what was really seen on the deck, and what was only tested on the PC.

## Before a change is done

1. `tools/host/tests.sh` passes (all groups; about a minute), and `SAN=address,undefined tools/host/tests.sh unit <group>` for what you touched.
2. You've looked at pictures of both screens (`tools/host/go.sh`, `scripts/*.txt`).
3. Both firmwares build. For anything that touches the chip (memory, threads, start-up) run it in `tools/qemu` too: some crashes only show there.
4. README, DESIGN and the app's topic in Help (`os/apps/app_help.cpp`) say how it is now.

## How it's built

- Core 2 is the computer. Core 1 only does input and output for it, over the link (`shared/bus.h`). An app is one file, `os/apps/app_NAME.cpp`, with a
  `TANDEM_APP(...)` line, and is a process with a window. Don't put app code on Core 1.
- New messages on the link go **at the end** of the lists in `bus.h`, and an app copes with a Core 1 that doesn't know them (-ENOSYS).
- An app's stack is in PSRAM: nothing that stops the cache (flash writes, `esp_mmu_*`) from an app's thread. No floating point before `main`.
- The theme `th` is shared by all threads: read it, never change it to draw something.
- `third_party` and the generated files (`os/ui/assets.*`, `art.cpp`, `frozen_content.c`, ...) are made by scripts in `tools`: change the source and run those.

## How it looks and feels

- Clean, calm, Apple or Google like. Colour means something; no rings, no pills. Quick, and no tearing.
- Everything works with a finger **and** with the keys. Big targets.
- One key for one thing, and never two keys for the same: Esc home, Del back, Enter opens, `;` `,` `.` `/` the arrows, Alt 1 to 9 an app's pages, Opt the
  system, Opt B the bottom screen's page, Ctrl the app's commands. The bottom screen shows the keys, or something of the app's own.
- The person sees "Core 1" and "Core 2". Original names, art, maps and games only.
- Words on the screen are short and plain; an error says what to do about it.

## Working together

- Pull before you start. Work on a branch, open a pull request, and don't force-push `main`.
- Commit and push only when your person asks.
- A new version for the decks is a release, `tandem-YYYY.MM.DD`, made with `tools/release.sh` from a commit that's on GitHub. Both cores together, always.
