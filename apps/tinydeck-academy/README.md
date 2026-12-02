# Academy

Thousands of free courses on the deck, with no internet: every book of English **Wikibooks** (about
3,000 courses in 400+ subjects, Wikijunior's children's books included), with their figures and
formulas, on the SD card.

- **Cardputer (bottom):** the course catalogue.
  - Continue where you left off.
  - Subjects, from broad to narrow.
  - Best courses: the featured and complete ones.
  - My courses, with how far you are in each.
  - Search over every course and lesson title.
  - In a lesson: where you are, and the lesson's sections.
- **CYD (top):** the lesson, set like a textbook page.
  - Serif text, headings, lists, tables and code blocks.
  - Figures with captions, formulas drawn as in the book, and words in other scripts (Japanese, Greek, Arabic…).
  - Tap a link to follow it. Tap the right or left edge to turn the page.

Everything is free to copy:
- Text: Wikibooks contributors, CC BY-SA 4.0.
- Figures: Wikimedia Commons, each under its own free licence.

## Keys

| Where | Key | |
|---|---|---|
| Anywhere | type letters | search |
| | `Opt` | home |
| | `Ctrl` `+` / `-` | text size |
| | `G0` held 2 s | TinyDeck Home |
| Lists | `;` `.` | up / down |
| | `[` `]` | a page up / down |
| | `Enter` or `/` | open |
| | `` ` `` or `,` | back |
| Reading | `Space`, `]`, `Fn+.` | next page. At the end of a lesson, the next lesson (the one you leave counts as read). |
| | `[`, `Fn+;` | previous page |
| | `;` `.` | scroll a little |
| | `N` / `P` | next / previous lesson |
| | `,` `/` then `Enter` | choose a link and follow it |
| | `Tab` | the lesson's sections |
| | `` ` `` | back to the course |

Progress and settings are kept in `/academy_progress.txt` on the card.

## The pack (made on the PC)

`tools/mkacademy.py` builds `data/academy/pack/academy` (several GB). **Copy that folder to the card's
top level as `/academy`, with the card in the PC.** It is too big to send over USB.

It needs these in `data/academy/`:

| File | From |
|---|---|
| `zim/wikibooks_en_all_maxi_2026-10.zim` (4.7 GB) | https://download.kiwix.org/zim/wikibooks/: every page rendered, the pictures included |
| `dump/enwikibooks-latest-{page,linktarget,categorylinks}.sql.gz` | https://dumps.wikimedia.org/enwikibooks/latest/: the subjects and how complete each book is |
| `dump/enwikibooks-latest-pages-articles.xml.bz2` | the same place: only used to spot decorative pictures (used on many pages) |
| `mathjax/node_modules` | `npm install mathjax-full@3.2.2` in `data/academy/mathjax` (Node.js 18+) |

It also needs these Python packages: `libzim`, `lxml`, `pillow`, `cairosvg`, `unidecode` (bundled in
`tools/unidecode`), and Noto fonts (`fonts-noto-core`, `fonts-noto-cjk`) for the other scripts.

```sh
python3 tools/mkacademy.py            # all stages; each one is cached in data/academy/cache
python3 tools/mkacademy.py pack --sample   # a dozen books, for trying things out (data/academy/pack-sample)
```

The stages:
1. **struct:** books, subjects and completeness, from the SQL tables.
2. **html:** which pages the ZIM has.
3. **convert:** each page to Academy's lines (`tools/wbhtml.py`).
4. **formulas:** MathML → MathJax → 4-bit ink masks.
5. **figures:** to 256 colours, 300×220 at most.
6. **words:** other scripts, drawn with Noto.
7. **pack:** the files `shared/adata.h` describes.

## The app

```sh
tools/pack.sh           # both halves -> release/sdcard/tinydeck/apps/Academy
python3 ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0
tools/host/build.sh && tools/host/ui data/academy/pack-sample t:calculus k:enter shot:x   # the app on the PC
```

It is built on TinyDeck Writer's page engine (via TinyDeck Wiki):
- The Cardputer lays out the lesson and sends the CYD a display list.
- The CYD draws it with the Liberation fonts in 16-row bands.
- Pictures are display-list items. The CYD asks for the ones it lacks (`W_IMG_NEED`), the Cardputer sends them from the card (`W_IMG_DATA`), and the CYD unpacks them with the ESP32 ROM's inflate into a cache of about 100 KB.
