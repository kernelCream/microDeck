# MicroKnowledge

An offline research station for the microDeck. The Cardputer is the computer: you search, type and
choose there. The CYD above is its big screen: articles, guides, lessons, your notes as you write them,
and flash cards. Everything lives on the SD card; nothing needs the internet.

| App | What it is | On the card |
|---|---|---|
| **Encyclopedia** | Search titles, browse topics, related articles, saved and history | `/wiki/simple` (TinyDeck Wiki's pack) |
| **Notes** | A Markdown notebook with folders, search, to-dos, `[[links]]` to anything, and cards in notes | `/notes` (shared with TinyDeck Notes) |
| **Learn** | Courses of lessons, with progress and course flash cards | `/knowledge/learn` |
| **Reference** | Guides on shelves, searchable down to each section | `/knowledge/reference` |
| **Flashcards** | Decks with spaced repetition; make cards on the deck, or import Anki text | `/knowledge/cards` |

**Home.** The CYD shows a dashboard: each app's numbers, what's due, where you were. Type on the home
screen to search **everything at once**. Results come grouped by app, and the one you pick previews
on top.

## Keys

| Where | Key | |
|---|---|---|
| Lists | type | search (in that app; on home: everywhere) |
| | `;` `.` | up / down; `[` `]` a page |
| | Enter or `/` | open |
| | `` ` `` or `,` | back (clears a search first) |
| | Tab | the menu: new things, actions |
| Reading | `;` `.` | scroll the page on the CYD; `[` `]` or Space a page |
| | `,` `/` | pick the previous / next link on show; Enter follows it |
| | Tab | contents (moving through it scrolls the CYD) and actions |
| | F | save it (Saved lists, in the Encyclopedia) |
| | R, N | related articles, a new note about it (Encyclopedia) |
| | at the end: Enter | lesson done, the next one (Learn); M marks, N / P next / previous |
| Note | type | write: Markdown, shown formatted on the CYD as you go |
| | Fn `;` `.` `,` `/` | move (Ctrl: top, bottom, line start, end); Fn `[` `]` a page |
| | Enter | a new line; lists carry on (an empty item ends one) |
| | Ctrl Enter | tick / untick a `- [ ]` line |
| | Ctrl L | open the `[[link]]` the cursor is in |
| | Tab | link to an article, note, guide or lesson; study the note's cards; move; delete |
| | `` ` `` | done (it saves itself a second after you stop typing too) |
| Notes list | Ctrl N | a new note; Del deletes (asks first) |
| Studying | Space or Enter | show the answer |
| | 1 2 3 4 | again, hard, good, easy (Enter: good) |
| Anywhere | G0 held 2 s | TinyDeck Home |

On the CYD: drag to scroll, tap a link to follow it, tap a home row to open that app, tap a card to
turn it over.

## Your own content

Everything is plain text, so it can be written on any computer.

**Reference guides:** Markdown files in `/knowledge/reference/<Shelf>/`. The first `# heading` is the
title; `##` headings are the parts that search and Contents find. A number at the start of a file or
folder name sets the order and isn't shown (`2 Linux/1 Shell commands.md`).

**Courses:** a folder in `/knowledge/learn/` with lessons as Markdown files (in file-name order) and a
`course.txt`:

```
name = Electronics basics
subject = Electronics
level = beginner

A paragraph about the course (everything after the blank line).
```

A `cards.txt` beside the lessons becomes the course's deck.

**Decks:** one text file each in `/knowledge/cards/`. A first line `# Name` names it. Cards can be
written three ways:

```
front<Tab>back          (Anki: File > Export > Notes in Plain Text)
front :: back
Q: a question
A: its answer
```

Anki's HTML (`<br>`, `<b>`) and `\n` become plain lines. Any note line `question :: answer` is a card too
(note Tab, *Study this note's cards*).

**Links:** `[[Title]]` in a note, guide or lesson opens a note of that title, then a guide, then a
lesson, then the encyclopedia article. `[text](w:Title)` and `[text](r:Shelf/File.md)` also work.

**The encyclopedia** is TinyDeck Wiki's pack, built by `apps/tinydeck-wiki/tools/mkwiki.py` from a
Wikipedia dump (Simple English: 286,133 articles, about 450 MB). Copy it to the card's top level as
`/wiki/simple`, with the card in the PC.

## How it remembers

- `/knowledge/state.txt`: saved items, history (the home screen's *Continue*), where you stopped in
  each page, the lessons done, and the study day.
- `/knowledge/srs.txt`: each card's schedule (SM-2: interval in days and an ease that grows with easy
  answers and shrinks with misses). A card is known by its deck and its front, so fixing a back keeps
  its progress.
- **The study day.** When TinyDeck Home has set the clock from Wi-Fi, days are real days. Off grid,
  without a clock, a new study day starts each time the deck is switched on again (or after 8 hours
  on), so cards still come back on later days.

## How it works

| Folder | |
|---|---|
| `shared/kn_link.h` | the link (2 Mbaud): a document goes as `KL_DOC` + `KL_DATA` pieces; commands scroll, anchor, pick links; the CYD answers with the link followed and the part on show |
| `shared/kn_md.h` | Markdown laid out and drawn: wrapping by real glyph widths, tables whose columns line up when they fit, links found, picked and tapped |
| `shared/kn_cyd.h` | the CYD's side: the document, the dashboard, scrolling, touch |
| `shared/kn_app.cpp` | the frame: pages on a stack, the list every app is built from, typing a line, what the CYD is told |
| `shared/kn_pages.cpp` | the five apps, the reader, the note editor, studying, search across everything |
| `shared/kn_lib.cpp` | the library on the card: files, search, progress, the scheduler, the encyclopedia's text turned into Markdown |
| `shared/wdata.cpp` | TinyDeck Wiki's pack reader |
| `cardputer/` | ESP-IDF: keys, SD card, the link, the loop |
| `cyd/` | PlatformIO / Arduino / LovyanGFX: the screen and touch (`-DKN_CYD` leaves the Cardputer-only fonts out) |
| `content/` | the starter library: 21 guides on 6 shelves, 4 courses, 3 decks, a welcome note |
| `tools/` | `mkfonts.py` (Ubuntu Sans fonts with Greek, sub/superscripts, Windows-1252), `pack.sh`, `host/` (the PC simulation) |

## Build, test, send to the card

```sh
tools/pack.sh                                                    # both halves + the library -> release/sdcard
python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0   # Home on its home screen
```

`push.py` only adds and replaces files, so notes, progress and your own decks stay. Pushing again does
replace the starter decks and guides with these copies.

On the PC, both chips' code runs together and saves both screens as pictures:

```sh
cd tools/host && ./build.sh && ./sd.sh
./build/sim out/sd 't:resistor' 'w:400' 's:search' 'k:enter' 'w:400' 's:article' 'k:tab' 's:contents'
```

Steps: `t:` types, `k:` presses (`enter back tab up down left right bs space pgup pgdn`, `ctrl+n`,
`fn+down`, a character), `w:` waits in ms, `s:` saves `out/<name>.ppm`, `tap:x,y` taps the CYD,
`check:text` fails unless the CYD's page has it. Build with
`SAN="-fsanitize=address,undefined"` to check memory.

The starter library is original writing, free to use and change. The encyclopedia's text is
Wikipedia's (CC BY-SA 4.0).
