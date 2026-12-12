// TinyDeck Home: the link between the chips (Cardputer G3/G4 <-> CYD UART0, 2 Mbaud).
//
// The Cardputer runs the logic and the keyboard; the CYD draws its own, richer view of the same page
// from small messages (no pixels cross), handles touch, and lends its own radios (a second Wi-Fi for
// the other half of the channels, and Classic Bluetooth, which the S3 doesn't have).
//
// Frame: A5 48 | type | len LE16 | payload | CRC16-CCITT LE (over type, len, payload)
//
// Switching firmware: the Cardputer sends L_LAUNCH, the CYD answers L_LAUNCH_OK, sets its boot
// partition and restarts; then the Cardputer does the same. Every app on both chips knows the way
// back: the Cardputer app sends TDK_HOME_MAGIC down the same wire before it restarts into Home.
#pragma once
#include <stdint.h>
#include <string.h>
#include "model.h"

#define LINK_BAUD 2000000
#define LINK_PROTO 2   // 2: Status has the weather
#define TDK_HOME_MAGIC "!TDHOME!"

enum PageId : uint8_t {
    P_HOME, P_LAUNCH, P_MENU, P_WIFI_SCAN, P_WIFI_CHAN, P_WIFI_MON, P_WIFI_ALERT, P_BLE, P_BLE_FIND, P_BT_CLASSIC,
    P_IR, P_SSH, P_LEVEL, P_SYSMON, P_TEXT,
    P_SAVER,   // the screensaver: a desk clock on the CYD, the Cardputer's screen off
    P_FILES,   // Files: a folder (L_MENU rows, FI_* kinds in their flags; the page's title is the path)
    P_FVIEW,   // Files: a file being read (L_TEXT: #name, #details, its lines; the page's sub 1 = fixed width)
    P_MORE,    // More Apps: the second carousel (the home screen's look; L_HOMEAPPS holds its apps)
};
// a Files row's kind, in the high nibble of its flags (the low nibble keeps the MI_* bits)
enum { FK_FILE, FK_DIR, FK_SD, FK_SNAKE, FK_TERM, FK_FLASH, FK_PART, FK_APP, FK_TEXT, FK_IMAGE, FK_CODE };
static inline uint8_t fk_flags(int kind, uint8_t mi = 0) { return (uint8_t)(kind << 4 | (mi & 15)); }

enum : uint8_t {
    // Cardputer -> CYD
    L_HELLO = 0x01,     // u8 proto
    L_STATUS = 0x02,    // Status
    L_PAGE = 0x03,      // PageMsg
    L_LAUNCH = 0x04,    // u8 app: switch to it
    L_TOAST = 0x05,     // u8 kind (0 info 1 good 2 bad), u8 tenths, text
    L_MENU = 0x06,      // MenuHead, then items: u8 len label, u8 len value, u8 flags ...
    L_APS = 0x07,       // u8 first, u8 total, WifiAp x n
    L_CHAN = 0x08,      // u8 ch, ChanStats (one channel's last second)
    L_BLE = 0x09,       // u8 first, u8 total, BleDev x n
    L_LEVEL = 0x0A,     // float pitch, roll (deg), u8 held
    L_TERM = 0x0B,      // terminal bytes (SSH)
    L_TEXT = 0x0C,      // u8 first line, text lines separated by \n (a text page: about, help, results)
    L_IRKEY = 0x0D,     // u8 button that was sent, u8 ok
    L_ALERT = 0x0E,     // u8 kind, u8 ch, i8 rssi, u8 bssid[6], text: a security alert
    L_RADIO = 0x0F,     // RadioCmd: what the CYD's radios should do
    L_SD_BEGIN = 0x10,  // u32 size, u32 crc32, [u8 len + the app's folder]: an app's CYD half follows (a CYD-S3 picks the slot by the name)
    L_SD_DATA = 0x11,   // u32 offset, bytes
    L_SD_END = 0x12,    // that was all: check it and keep it
    L_SYS = 0x13,       // u8 kind (SYS_K_*), then the Cardputer's SysStatic / parts / SysDyn / tasks
    L_ALONE = 0x14,     // the app's name: it's starting on the Cardputer alone (no half for this CYD): say so, not "waiting"
    L_HOMEAPPS = 0x15,  // u8 total, u8 first, then HomeApp x n: the home screen's list (the tools and the SD apps)
    L_BAUD = 0x16,      // u32 baud: both ends move the link to it (the CYD answers L_BAUD_OK first, at the old one)
    // CYD -> Cardputer
    L_REQ = 0x40,       // say everything again
    L_TOUCH = 0x41,     // u8 page, u8 action, u8 index
    L_YSTAT = 0x42,     // ChipInfo of the CYD
    L_YAPS = 0x43,      // WifiAp x n found by the CYD's radio
    L_YCHAN = 0x44,     // u8 ch, ChanStats from the CYD's channels
    L_YBT = 0x45,       // BleDev x n: Classic Bluetooth devices
    L_LAUNCH_OK = 0x46, // u8 app
    L_YSYS = 0x48,      // the same from the CYD
    L_SD_ACK = 0x47,    // u8 status (SD_*), u32 offset: where the CYD's "sd" slot stands
    L_BAUD_OK = 0x4A,   // u32 baud: the CYD is moving to it
    L_YCHIP = 0x49,     // CydChip: which CYD this is (sent with L_YSTAT; a CYD that never sends it is a classic one)
};

// the CYDs the deck knows: their apps' CYD halves are built for each (an ESP32 image doesn't run on the C5)
enum : uint8_t { CYDK_ESP32, CYDK_C5, CYDK_S3 };
struct CydChip { uint8_t kind; uint8_t cores; uint16_t psram_mb; uint32_t sd_slot; };   // CYDK_*, the "sd" slot's size
// where a CYD half lives on the card, for this CYD: "cyd" (classic) or "cyd-c5"
static inline const char *cyd_dir(uint8_t kind) { return kind == CYDK_C5 ? "cyd-c5" : kind == CYDK_S3 ? "cyd-s3" : "cyd"; }

struct PageMsg { uint8_t page, sel, sub, flags; int16_t arg; char title[26]; };
struct MenuHead { uint8_t n, sel, top, flags; char title[24]; };   // flags: 1 = it has values on the right
enum { MI_TOGGLE_ON = 1, MI_DISABLED = 2, MI_DANGER = 4, MI_HEADER = 8 };

enum : uint8_t { SD_FAIL, SD_READY, SD_HAVE, SD_RESYNC, SD_DONE };

// touch actions
enum : uint8_t { TA_SELECT, TA_OK, TA_BACK, TA_BUTTON, TA_LEFT, TA_RIGHT, TA_SCROLL };   // TA_SCROLL: index = 128 + lines (a finger dragging a page)

// what the CYD's radios do
enum : uint8_t { RC_OFF, RC_WIFI_SCAN, RC_WIFI_MON, RC_BT_SCAN };
struct RadioCmd { uint8_t mode; uint8_t ch_lo, ch_hi; uint8_t pad; };

static inline uint16_t link_crc16(const uint8_t *p, int n, uint16_t c)
{
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}

#define LINK_MAX 512
typedef struct {
    uint8_t buf[3 + LINK_MAX + 2];
    int state, pos, need;
    uint32_t errors;          // frames that failed the checksum
} link_parser_t;

static inline int link_feed(link_parser_t *p, uint8_t c, uint8_t *type, const uint8_t **payload, int *len)
{
    switch (p->state) {
        case 0: if (c == 0xA5) p->state = 1; return 0;
        case 1: p->state = c == 0x48 ? 2 : (c == 0xA5 ? 1 : 0); p->pos = 0; return 0;
        case 2:
            p->buf[p->pos++] = c;
            if (p->pos == 3) { p->need = p->buf[1] | p->buf[2] << 8; p->state = p->need <= LINK_MAX ? 3 : 0; }
            return 0;
        default:
            p->buf[p->pos++] = c;
            if (p->pos < 3 + p->need + 2) return 0;
            p->state = 0;
            if ((p->buf[3 + p->need] | p->buf[4 + p->need] << 8) != link_crc16(p->buf, 3 + p->need, 0xFFFF)) { p->errors++; return 0; }
            *type = p->buf[0];
            *payload = p->buf + 3;
            *len = p->need;
            return 1;
    }
}

static inline int link_frame(uint8_t *out, uint8_t type, const void *payload, int n)
{
    out[0] = 0xA5; out[1] = 0x48; out[2] = type; out[3] = (uint8_t)n; out[4] = (uint8_t)(n >> 8);
    if (n) memcpy(out + 5, payload, n);
    uint16_t c = link_crc16(out + 2, 3 + n, 0xFFFF);
    out[5 + n] = (uint8_t)c;
    out[6 + n] = (uint8_t)(c >> 8);
    return n + 7;
}

// a menu as it crosses the wire (and as both screens draw it)
struct MenuView {
    char title[24];
    uint8_t n, sel, top, flags;
    struct Item { char label[28]; char value[24]; uint8_t flags; } items[24];
};

static inline int menu_pack(const MenuView &m, uint8_t *out, int cap)
{
    MenuHead h = {m.n, m.sel, m.top, m.flags, {0}};
    memcpy(h.title, m.title, sizeof h.title);
    int k = sizeof h;
    memcpy(out, &h, k);
    for (int i = 0; i < m.n; i++) {
        int ll = (int)strlen(m.items[i].label), vl = (int)strlen(m.items[i].value);
        if (k + 3 + ll + vl > cap) break;
        out[k++] = (uint8_t)ll; memcpy(out + k, m.items[i].label, ll); k += ll;
        out[k++] = (uint8_t)vl; memcpy(out + k, m.items[i].value, vl); k += vl;
        out[k++] = m.items[i].flags;
    }
    return k;
}

static inline bool menu_unpack(MenuView &m, const uint8_t *p, int len)
{
    if (len < (int)sizeof(MenuHead)) return false;
    MenuHead h;
    memcpy(&h, p, sizeof h);
    memcpy(m.title, h.title, sizeof m.title);
    m.title[sizeof m.title - 1] = 0;
    m.sel = h.sel, m.top = h.top, m.flags = h.flags;
    int k = sizeof h, n = 0;
    while (n < h.n && n < 24 && k < len) {
        int ll = p[k++];
        if (k + ll > len) break;
        int c = ll < 27 ? ll : 27;
        memcpy(m.items[n].label, p + k, c); m.items[n].label[c] = 0; k += ll;
        int vl = p[k++];
        if (k + vl > len) break;
        c = vl < 23 ? vl : 23;
        memcpy(m.items[n].value, p + k, c); m.items[n].value[c] = 0; k += vl;
        m.items[n].flags = k < len ? p[k++] : 0;
        n++;
    }
    m.n = (uint8_t)n;
    return true;
}
