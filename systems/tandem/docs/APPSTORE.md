# The app store (planned, not started)

**None of this exists yet.** It's what the owner wants, what's true of Tandem today, and what has to be decided first.

## What it should do

People choose which apps are on their deck.

1. They open **App Store** on the deck and see the apps there are: name, picture, what it does, its size, installed or not.
2. They choose one and press Install.
3. **If there isn't room**, the store says how much is missing and shows the installed apps with their sizes. They pick what to delete, the space adds
   up as they do, and nothing is deleted before they agree.
4. It downloads the app over Wi-Fi, checks it, and installs it. It's then in the menu like any other, with no computer and no cable.
5. Apps can be deleted and updated from the store as well.

## How it is today

- Every app is compiled into Core 2's one image and registers itself with `TANDEM_APP`. **None can be added or removed on its own yet**: that's the real
  work here, and the store's pages are the smaller part.
- Core 2's flash: 6 MB for the system, 3.8 MB of it used; 10 MB for files (`cyd/partitions.csv`). There is one system slot, so the running system can't
  replace itself safely. The SD card has lots of room but is slow (320 KB/s, over the link).
- At the start the program is copied to PSRAM and runs from there. About 5 MB of PSRAM is free with the system up, and open apps share it.
- Core 1's firmware has nothing of any app in it: installing an app only concerns Core 2.
- Python scripts already run from files, with windows only through `deck.picture`.

## To decide first

How an app becomes something that can be installed. Three ways, none tried:

| | For | Against |
|---|---|---|
| Apps as loadable modules: built on their own, loaded from flash into PSRAM when opened | real apps at full speed; only what's installed takes room | needs a loader, a fixed list of functions the system offers, and version numbers for it; code from a module runs with all rights |
| Apps in Python | nearly there; small; can't crash the system so easily | needs a windows and widgets library for Python; too slow for things like Rally or Maps |
| A whole image put together for the chosen apps | no loader | something has to build each combination; every install rewrites and restarts the system; needs a second slot |

The first fits the wish best. A sensible first step is one small app (Level) made loadable, and measured: its size, how long it takes to open, its memory.

## Whatever is chosen

- System apps can't be deleted: Terminal, Files, Settings, Help and the store.
- A package has a name, a version, its size, the oldest Tandem it runs on, a checksum **and a signature** that the deck checks. Only over HTTPS.
- A download goes to a temporary file, is checked, and only then takes the old one's place: pulling the plug in the middle leaves a working deck.
- Room is worked out before the download, with some to spare for the file system. Big data (maps, courses) goes to the card and is counted apart.
- Deleting an app asks about its files and settings, and keeps them unless told otherwise.
- Tests on the PC for: no room, no Wi-Fi, a cut in the middle, a damaged package, a wrong signature, a version too new.
