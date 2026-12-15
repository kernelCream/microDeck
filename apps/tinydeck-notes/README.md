# TinyDeck Notes

Quick notes and checklists. You write on the Cardputer, and the CYD shows the note in big, anti-aliased
type: something you can leave up on the desk. Everything but the typing can be done by touch on the top
screen: open, start, pin and delete notes, tick boxes, move the cursor, set a line's style.

- **Start a note by typing.** In the list, any letter starts a new note with it. Notes save themselves
  about a second after you stop typing, and again when you leave the editor. An emptied note is deleted.
- **Lists that carry on.** Enter after a `- item` or `[ ] item` starts the next one. Enter on an empty
  item ends the list.
- **One key for line style.** Tab cycles the current line through text, `[ ]` to do, `- ` bullet and
  `# ` heading.
- **Tick from either screen.** Ctrl+Enter on the Cardputer, or tap the box on the CYD (it works from the
  list too, and saves straight to the card).
- **Plain text files.** Each note is a `.txt` file in `/notes` on the SD card (the same folder the Etsy
  app's Notes tool uses), so they open anywhere. The first line is the title. Pins are kept in
  `/notes/.pinned`.

## Keys

| Where | Key | |
|---|---|---|
| List | `;` `.` | up / down (Fn `[` `]` a page) |
| | Enter or `/` | open |
| | any letter | a new note starting with it (Space: an empty one) |
| | Tab | pin / unpin (pinned notes stay on top) |
| | Del | delete (Enter confirms, `` ` `` keeps) |
| Editor | type | write |
| | Fn `;` `.` `,` `/` | move the cursor (with Ctrl: top / bottom, line start / end) |
| | Fn `[` `]` | page up / down |
| | Del, Fn Del, Ctrl Del | delete back, forward, a word |
| | Tab | line style: text, to do, bullet, heading |
| | Ctrl Enter | tick / untick (makes the line a to do if it isn't one) |
| | `` ` `` or G0 | done: back to the list |
| Anywhere | G0 held 2 s | TinyDeck Home (the note is saved first) |

## Touch (the top screen)

| Page | Touch | |
|---|---|---|
| Notes (the list) | tap a note | open it (the Cardputer's list follows) |
| | **+** | a new note (type it on the keyboard) |
| A note | tap a box | tick / untick (saved straight to the card) |
| | tap the text | write there: the editor opens with the cursor where you tapped |
| | pin, bin, pencil | pin / unpin, delete (Keep or Delete to answer), write at the end |
| | **‹ Notes**, or swipe right | back to the list |
| Writing | tap the text | the cursor goes there |
| | box, bullets, **H** | the cursor's line becomes a to do, a bullet or a heading (tap again: plain text); the one it is now is lit |
| | **Done**, or swipe right | stop writing (the note stays open) |
| | **‹ Notes** | stop writing, back to the list |
| Anywhere | drag | scroll (let go moving and it glides on) |

Controls light the moment a finger lands, before the Cardputer answers. Key hints fade in at the foot
of the CYD while you use the keys, then fade out so the page stays clean. After a minute without keys
or touches the Cardputer dims; the CYD stays on.

On the CYD-S3 each frame is drawn whole and sent in one go, so scrolling doesn't tear. The classic CYD
gets the same pages (resistive touch, drawn in bands).

## Note format

```
Groceries            <- the first line is the title
[ ] Oat milk         <- to do ("- [ ] " works too)
[x] Coffee           <- done
- Pasta              <- bullet ("* " too)
# For Sunday         <- heading
```

## Layout

| Folder | |
|---|---|
| `cardputer/` | ESP-IDF: list, editor, SD storage (`main/store.cpp`), the link, what the CYD's taps ask (`touch_do`). Drivers come from TinyDeck Home. |
| `cyd/` | PlatformIO / Arduino / LovyanGFX: lays out and draws the pages, touch. Envs `cyd-s3` (the CYD-S3) and `cyd` (the classic CYD). |
| `shared/` | `notes_link.h` (protocol), `notes_text.h` (line styles, wrapping), `notes_view.h` (both screens' drawing, and where the CYD's controls sit), `notes_font.h` + `notes_fonts.h` (fonts). |
| `tools/mkfonts.py` | Renders Ubuntu Sans (Ubuntu Font Licence) into VLW fonts in `shared/notes_fonts.h`. |
| `tools/host` | `./build.sh && ./build/preview <list\|list2\|press\|note\|edit\|editlist\|empty\|confirm\|nosd\|long>` draws both screens on the PC (`out/*.ppm`) and checks that the CYD's 24-row bands match a whole-frame render. |

## Build and install

```
tools/pack.sh                                                     # all three halves -> release/sdcard/tinydeck/apps/Notes
python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0   # with Home on its home screen
```

Then pick **Notes** in Home's SD apps.
