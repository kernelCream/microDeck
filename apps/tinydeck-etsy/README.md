# TinyDeck Etsy (Etsy Orders for Cardputer ADV)

Firmware that turns an M5Stack Cardputer ADV into an Etsy order monitor. It talks
directly to the Etsy Open API v3 over verified HTTPS (no server needed).

- **To Ship** tab: paid, unshipped orders with color-coded ship-by deadlines
- **Shipped** tab: every shipped order, with delivery status (Pre-transit, In
  transit, Out for delivery, Delivered, Delivery alert)
- **Payouts** tab: every payout Etsy has sent to your bank, with the all-time
  total; Enter shows totals per year
- **Account** tab: current Etsy balance, pending money from paid orders not
  shipped yet, all-time orders received (with canceled and items sold), and
  the total paid to your bank
- **Instagram** tab (optional): followers with gained/lost today and over 7
  days, today's reach, views and interactions, and your latest posts; Enter
  shows everything for today and the last 7 days
- Order detail: ship-to address, items, variations and personalization, buyer
  note, gift message, totals, shipping method and tracking
- **Tools** (press T): level, calculator, notes, timer, WiFi analyzer, sound
  meter and guitar tuner, TV remote, dice / coin / password, flashlight. They
  only use hardware built into the Cardputer ADV (see [Tools](#tools))
- Syncs every 5 minutes, beeps and wakes the screen on new orders
- Keeps the shipped history, order details and payouts on the microSD card
  (`/etsy/<shop id>/`). Without a card the shipped list is capped at 60 and
  nothing is kept after a restart.

Etsy's API has no access to buyer messages (reading or replying), so they can't
be shown here.

## On the TinyDeck (both screens)

The app runs as the SD app **Etsy**: the Cardputer keeps its screen, keys and all the syncing; the
CYD above shows what deserves the big screen, sent over the EXT header (`shared/etsy_link.h`):

- The tabs: To ship, Shipped and Payouts as lists to tap; Account (balance, pending, paid to the
  bank, the order counts) and Instagram (followers, today / 7 days, latest posts) as dashboards.
- An order in full (ship-to, items and options, buyer note, gift, tracking, payment). Shipped orders
  come from the SD card cache.
- Help, Info and the other documents, the Wi-Fi setup and the Tools menu.

While the Cardputer scrolls an order or document, the CYD follows; otherwise drag on the CYD to
scroll. When the Cardputer dims, so does the CYD. Hold G0 for 2 s to go back to TinyDeck Home.
The CYD's fonts are ASCII: accents are dropped and currency signs become codes (EUR, GBP).

### Touch (the top screen)

Everything but typing (the Wi-Fi password, the tools' own keys) can be done on the CYD:

| Where | Touch | |
|---|---|---|
| Tabs | the tab bar, or swipe across | To ship / Shipped / Payouts / Account / Instagram |
| To ship, Shipped | tap an order | open it (on both screens) |
| Payouts | tap a payout; the total at the top | pick it; the totals by year |
| Account, Instagram | the header | the explanations / every stat and post |
| | **...** (top right) | the menu: sync now, refresh the tab, tools, Wi-Fi, info, help, brightness |
| An order | **<** **>** in the bar | the previous / next order |
| Anywhere | **< Back**, or swipe right | back |
| Tools | tap a tool | open it (it runs on the Cardputer); **Close the tool** to leave it |
| Wi-Fi | tap a network; **Rescan** | pick it (type the password on the Cardputer, then **Connect**) |
| Setup | **Wi-Fi**, **Tools**, **Info** | |

Drag to scroll (it glides on when let go). A row or button lights the moment a finger lands. The lists
come over a window of 40 rows at a time (the shipped history can be thousands long); rows scrolled to
before they arrive show as grey bars for a moment. On the CYD-S3 each frame is drawn whole and sent in
one go; the classic CYD gets the same pages, drawn in 40-row bands.

| Folder | |
|---|---|
| `cardputer/` | the app (PlatformIO, Arduino); `src/deck.cpp` builds the CYD's panels, the view and the list's rows, and queues its taps |
| `cyd/` | the CYD side (PlatformIO, Arduino, LovyanGFX): envs `cyd-s3` (the CYD-S3) and `cyd` (the classic CYD) |
| `shared/` | `etsy_link.h` (the link), `etsy_view.h` (the CYD's pages, layout and drawing, and where its controls sit) |
| `tools/host` | `./build.sh` draws the CYD's pages on the PC (`out/*.png`), whole and in bands |

Build all three halves, pack, and send to the card while TinyDeck Home is on its home screen:

```
tools/pack.sh                                                     # -> release/sdcard/tinydeck/apps/Etsy
python ../../home/tinydeck-home/tools/push.py release/sdcard /dev/ttyACM0
```

## Build and flash on its own

```
cd cardputer
python -m platformio run -t upload --upload-port COM121
```

Every build also writes `cardputer/dist/EtsyCardputer-<version>.bin`, the app image M5Launcher
installs.

## Running from M5Launcher

The firmware runs as a Launcher app with no changes. Its settings (WiFi, Etsy,
Instagram) stay in the shared NVS partition, and its data stays in `/etsy/` on the SD card.

1. Copy the app to the SD card. While this firmware is running:
   `python cardputer/tools/sd_put.py` sends the newest `dist/` build over USB (about 45 s,
   checksummed). You can also copy the `.bin` with a card reader.
2. Install Launcher. Use the web flasher (https://bmorcelli.github.io/Launcher/,
   "Cardputer and Cardputer ADV"), or flash it with esptool but skip
   0x9000-0xDFFF so the settings in NVS survive.
3. In Launcher, choose SD > `EtsyCardputer-<version>.bin` > Install.

Turn the Cardputer on and Launcher's boot screen appears. Wait and it starts
this app; press Enter to stay in Launcher.

**Updating once Launcher is installed:** don't use `-t upload`, because it overwrites
Launcher. Build, run `python cardputer/tools/sd_put.py` while the app is running, then
reinstall from Launcher.

## First-time setup

1. Create an app at https://www.etsy.com/developers/register and add the callback
   URL `https://localhost:3003/oauth/redirect` to it.
2. On the Cardputer, pick your WiFi network and type its password.
3. With the Cardputer plugged in over USB, run `python cardputer/tools/etsy_setup.py`.
   It asks for the app's keystring and shared secret, opens the Etsy login in
   your browser, then sends the credentials to the device.

`python cardputer/tools/etsy_setup.py --status` prints device status.

### Delivery status and USPS tracking

Etsy only says whether an order was delivered, so without extra setup shipped
orders show **Shipped** until Etsy marks them **Delivered**. For pre-transit /
in-transit / out-for-delivery detail on USPS parcels:

1. Create an app at https://developers.usps.com and copy its Consumer Key and
   Consumer Secret.
2. Run `python cardputer/tools/etsy_setup.py --usps`. It checks the keys with USPS, warns
   if the app wasn't granted tracking, and sends them to the device.

USPS allows a new app about 60 calls an hour, so the device looks up one parcel
every 80 seconds and each parcel at most hourly, for orders from the last 120
days. Since April 2026 USPS may only show tracking to the account that bought
the label; labels bought through Etsy belong to Etsy's account, so lookups may be
refused. If that happens the device says so under Info (I) and keeps using
Etsy's delivered status.

### Payouts

Payouts are the `DISBURSE2` entries in Etsy's payment account ledger. The first
time, the device reads the ledger from the day the shop opened, a month at a
time, in the background; after that it checks every 30 minutes.

### Account

- **Current balance** is the running balance after the newest entry on Etsy's
  payment account ledger. Etsy adds an order to the ledger as soon as it's
  placed, so the balance already includes pending money. Some of it may be held
  in a reserve; the API doesn't say how much can be deposited.
- **Pending** is the part of the balance from paid orders you haven't shipped:
  each payment minus card processing fees, sales tax and Etsy's 6.5%
  transaction fee (which is how the ledger records it). Enter on the Account
  tab also shows balance minus pending.
- **Orders received** is Etsy's count of every receipt on the shop. Items sold
  is the shop's `transaction_sold_count`.

Order counts refresh every 15 minutes, the balance with the ledger check every
30 minutes. F on the Account tab re-checks everything now.

### Instagram

Needs an Instagram Business or Creator account and a Meta developer app:

1. developers.facebook.com: create an app (Business type) and add the
   **Instagram** product.
2. App roles > Roles > Add People > **Instagram Tester**, enter your handle,
   then accept the invite in Instagram (Settings > Apps and websites >
   Tester invites).
3. Instagram > API setup: **Add account**, then **Generate token** and copy it.
4. `python cardputer/tools/etsy_setup.py --instagram` and paste the token (right-click;
   it's hidden). The tool checks it with Instagram before sending it.

Instagram-login tokens (`IGAA...`) last 60 days; the Cardputer renews its token
every 5 days, so it keeps working while it's online at least once every couple
of months. The profile refreshes every 10 minutes, stats and posts every 30.
Follower gains are counted by the device from its own readings, so the 7-day
number fills in over the first week. Instagram holds back some stats until an
account has 100 followers and can take up to 48 hours to count them.

## Tools

Press **T** on any Etsy screen for a 3x3 grid of tools (1-9 opens one
directly, Esc / Del / `` ` `` goes back). Etsy and Instagram keep syncing while
the Tools menu is showing but pause while a tool is open, because a sync
blocks the device for a few seconds.

| # | Tool | What it does | Keys |
|---|------|--------------|------|
| 1 | Level | Bubble level when lying flat, inclinometer when standing on an edge (BMI270 IMU) | Enter zero here, C clear, X / Y flip an axis, S beep when level, Space hold |
| 2 | Calc | Expression calculator with history and live preview. `+ - * / % ^ !`, `x` also multiplies, `sqrt sin cos tan asin acos atan ln log log2 exp abs round floor ceil cbrt`, `pi e ans`. Starting with an operator continues from the last answer | Enter evaluate, Tab DEG/RAD, fn+; / fn+. recall, fn+Del clear, Esc exit |
| 3 | Notes | Plain-text notes in `/notes/*.txt` on the SD card, with a word-wrapping editor | N new, Enter open, D delete; editor: fn+arrows move, Ctrl+S save, Esc save and close |
| 4 | Timer | Stopwatch with laps; countdown that keeps running and rings even after you leave the tool | Tab switch; Space start/stop, L lap, R reset; countdown: type digits (`130` = 1:30), ; / . add or remove a minute |
| 5 | WiFi | Receive-only analyzer: nearby networks (signal, channel, security), 2.4 GHz channel congestion with the best channel for your router, signal tracker for finding an access point, CSV survey log | Tab list/channels, Enter track, S tracker beep, L start/stop logging to `/wifi/survey-*.csv` |
| 6 | Sound | Level meter (relative dBFS, not calibrated SPL) and a chromatic tuner that also names the guitar string | Tab meter/tuner, ; / . change A4 (415-466 Hz), R reset peak |
| 7 | Remote | TV remote through the built-in IR LED: Samsung, LG (many Vizio), Sony, Philips (RC5) | Tab brand, Enter power, ; / . volume, / , channel, M mute, I input, 0-9 digits |
| 8 | Dice | Dice (1-6 dice, d4-d100), coin flip with a tally, password / PIN generator (hardware RNG, no look-alike characters) | Tab mode, Space roll/flip/new, 1-6 dice count, D sides, ; / . password length, C character set |
| 9 | Light | Full-screen flashlight in white, warm, red, green or blue, with an SOS blinker | , / color, ; . brightness, S SOS |

Notes:

- The survey log has no GPS coordinates, since the ADV has no GPS. Columns:
  `MAC,SSID,AuthMode,FirstSeen,Channel,RSSI`.
- The mic and speaker share the I2S bus, so the speaker is off while Sound is
  open (the timer alarm shows on screen instead of beeping).
- IR codes cover common models; some TVs (especially newer Philips, which
  use RC6) won't respond.
- The Level's axis directions are a best guess; if the bubble moves the wrong
  way, press X or Y once (saved).
- Tool settings (level calibration, remote brand, last countdown...) are kept
  in NVS namespace `tools`.

## Keys

| Key | List | Order detail |
|-----|------|--------------|
| `;` `.` | move up / down | scroll |
| `,` `/` or Tab | switch tab | previous / next order |
| 1 - 5 | To ship / Shipped / Payouts / Account / Instagram | |
| Enter | open order (Payouts: totals by year; Account: explanations; Instagram: all stats and posts) | |
| F | full refresh of the tab | |
| Space | | page down |
| Del or `` ` `` | | back |
| R | sync now | sync now |
| I / H / W / B | info / help / WiFi / brightness | |
| T | tools menu | tools menu |

Badges in the list: **P** personalization, **M** note from buyer, **G** gift.

## Layout

- `src/etsy.cpp`: OAuth token refresh, receipts, delivered flags and payout
  ledger. Responses are stream-parsed through an ArduinoJson filter because
  the board has no PSRAM.
- `src/data.cpp`: shipped-history sync, USPS polling and the payout ledger scan
- `src/store.*`: microSD card storage (fixed-size record tables, order cache)
- `src/usps.cpp`: USPS APIs v3 tracking client
- `src/ui.cpp`: all drawing (240x135 sprite)
- `src/main.cpp`: screens, input, sync loop, USB serial setup protocol
  (also `GET <api path>` and `USPS <tracking number>` for debugging)
- `src/tools.cpp`: Tools menu and shared helpers (`src/tool.h` is the
  interface each tool implements); one `src/tool_*.cpp` per tool
- `src/certs.h`: trusted root CAs, generated by `tools/gen_certs.py`
- `tools/etsy_setup.py`: PC-side OAuth (PKCE) helper
