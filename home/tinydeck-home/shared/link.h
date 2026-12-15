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
    P_INSTALL, // an app going into both cores: a dial on each screen, the data crossing between them (L_INSTALL)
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
    L_SD_BEGIN = 0x10,  // u32 size, u32 id, [u8 len + the app's folder, [u8 flags (SDF_*)]]: an app's CYD half follows (a CYD-S3 picks the slot by the name)
    L_SD_DATA = 0x11,   // u32 offset, bytes
    L_SD_END = 0x12,    // that was all: check it and keep it (streaming: just "where are you?")
    L_SYS = 0x13,       // u8 kind (SYS_K_*), then the Cardputer's SysStatic / parts / SysDyn / tasks
    L_ALONE = 0x14,     // the app's name: it's starting on the Cardputer alone (no half for this CYD): say so, not "waiting"
    L_HOMEAPPS = 0x15,  // u8 total, u8 first, then HomeApp x n: the home screen's list (the tools and the SD apps)
    L_BAUD = 0x16,      // u32 baud: both ends move the link to it (the CYD answers L_BAUD_OK first, at the old one)
    L_INSTALL = 0x17,   // InstallMsg: how an install is going (P_INSTALL)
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

// An app's CYD half over the link. Two ways:
//  - block by block (a CYD without PSRAM): SD_READY after each 4 KB written to flash, the line quiet meanwhile;
//  - streaming (SDF_STREAM offered and the CYD has the PSRAM): SD_STREAM, then the whole image comes at the
//    link's full speed into PSRAM, at most SD_WINDOW bytes ahead of the last SD_STREAM ack (sent every 4 KB:
//    off = bytes in, in order). A gap: SD_RESYNC off, from there again. Once all of it is in the CYD writes
//    its flash (the line must be quiet for that: flash writes stop the UART's interrupt), SD_FLASH off as it
//    goes, then SD_DONE. Meanwhile the Cardputer writes its own half: both chips at once.
// The "id" is what tells two images apart: the CRC32 of the SHA-256 the image carries at its end (or of the
// whole file if it has none).
enum : uint8_t { SD_FAIL, SD_READY, SD_HAVE, SD_RESYNC, SD_DONE, SD_STREAM, SD_FLASH };
enum : uint8_t { SDF_STREAM = 1 };
#define SD_WINDOW 32768

// P_INSTALL: what the Cardputer says about an install (~10 Hz). The CYD knows its own part best while it
// receives and writes; the rest comes from here.
enum : uint8_t { IS_CHECK, IS_SEND, IS_WRITE, IS_WAIT, IS_START, IS_FAIL };       // the Cardputer's stage
enum : uint8_t { C2_WAIT, C2_RECV, C2_WRITE, C2_READY, C2_NONE, C2_FAIL };        // the CYD's part
struct InstallMsg {
    uint8_t stage, pct, core2, pct2;   // pct: the Cardputer's own progress, pct2: the CYD's (0..100)
    uint16_t accent, kbps;             // kbps: KB/s going over the link now (0: nothing)
    uint32_t baud;
    int16_t gap10, off10;              // the screens' fit (tenths of a mm), so the data lines up across the gap
    char name[24];
    char err[44];
};

// touch actions
enum : uint8_t { TA_SELECT, TA_OK, TA_BACK, TA_BUTTON, TA_LEFT, TA_RIGHT, TA_SCROLL };   // TA_SCROLL: index = 128 + lines (a finger dragging a page)

// what the CYD's radios do
enum : uint8_t { RC_OFF, RC_WIFI_SCAN, RC_WIFI_MON, RC_BT_SCAN };
struct RadioCmd { uint8_t mode; uint8_t ch_lo, ch_hi; uint8_t pad; };

// CRC16-CCITT, a byte at a time from a table (an app's half crosses at 5 Mbaud: bit by bit cost too much)
static inline uint16_t link_crc16(const uint8_t *p, int n, uint16_t c)
{
    static const uint16_t T[256] = {
        0x0000, 0x1021, 0x2042, 0x3063, 0x4084, 0x50A5, 0x60C6, 0x70E7,
        0x8108, 0x9129, 0xA14A, 0xB16B, 0xC18C, 0xD1AD, 0xE1CE, 0xF1EF,
        0x1231, 0x0210, 0x3273, 0x2252, 0x52B5, 0x4294, 0x72F7, 0x62D6,
        0x9339, 0x8318, 0xB37B, 0xA35A, 0xD3BD, 0xC39C, 0xF3FF, 0xE3DE,
        0x2462, 0x3443, 0x0420, 0x1401, 0x64E6, 0x74C7, 0x44A4, 0x5485,
        0xA56A, 0xB54B, 0x8528, 0x9509, 0xE5EE, 0xF5CF, 0xC5AC, 0xD58D,
        0x3653, 0x2672, 0x1611, 0x0630, 0x76D7, 0x66F6, 0x5695, 0x46B4,
        0xB75B, 0xA77A, 0x9719, 0x8738, 0xF7DF, 0xE7FE, 0xD79D, 0xC7BC,
        0x48C4, 0x58E5, 0x6886, 0x78A7, 0x0840, 0x1861, 0x2802, 0x3823,
        0xC9CC, 0xD9ED, 0xE98E, 0xF9AF, 0x8948, 0x9969, 0xA90A, 0xB92B,
        0x5AF5, 0x4AD4, 0x7AB7, 0x6A96, 0x1A71, 0x0A50, 0x3A33, 0x2A12,
        0xDBFD, 0xCBDC, 0xFBBF, 0xEB9E, 0x9B79, 0x8B58, 0xBB3B, 0xAB1A,
        0x6CA6, 0x7C87, 0x4CE4, 0x5CC5, 0x2C22, 0x3C03, 0x0C60, 0x1C41,
        0xEDAE, 0xFD8F, 0xCDEC, 0xDDCD, 0xAD2A, 0xBD0B, 0x8D68, 0x9D49,
        0x7E97, 0x6EB6, 0x5ED5, 0x4EF4, 0x3E13, 0x2E32, 0x1E51, 0x0E70,
        0xFF9F, 0xEFBE, 0xDFDD, 0xCFFC, 0xBF1B, 0xAF3A, 0x9F59, 0x8F78,
        0x9188, 0x81A9, 0xB1CA, 0xA1EB, 0xD10C, 0xC12D, 0xF14E, 0xE16F,
        0x1080, 0x00A1, 0x30C2, 0x20E3, 0x5004, 0x4025, 0x7046, 0x6067,
        0x83B9, 0x9398, 0xA3FB, 0xB3DA, 0xC33D, 0xD31C, 0xE37F, 0xF35E,
        0x02B1, 0x1290, 0x22F3, 0x32D2, 0x4235, 0x5214, 0x6277, 0x7256,
        0xB5EA, 0xA5CB, 0x95A8, 0x8589, 0xF56E, 0xE54F, 0xD52C, 0xC50D,
        0x34E2, 0x24C3, 0x14A0, 0x0481, 0x7466, 0x6447, 0x5424, 0x4405,
        0xA7DB, 0xB7FA, 0x8799, 0x97B8, 0xE75F, 0xF77E, 0xC71D, 0xD73C,
        0x26D3, 0x36F2, 0x0691, 0x16B0, 0x6657, 0x7676, 0x4615, 0x5634,
        0xD94C, 0xC96D, 0xF90E, 0xE92F, 0x99C8, 0x89E9, 0xB98A, 0xA9AB,
        0x5844, 0x4865, 0x7806, 0x6827, 0x18C0, 0x08E1, 0x3882, 0x28A3,
        0xCB7D, 0xDB5C, 0xEB3F, 0xFB1E, 0x8BF9, 0x9BD8, 0xABBB, 0xBB9A,
        0x4A75, 0x5A54, 0x6A37, 0x7A16, 0x0AF1, 0x1AD0, 0x2AB3, 0x3A92,
        0xFD2E, 0xED0F, 0xDD6C, 0xCD4D, 0xBDAA, 0xAD8B, 0x9DE8, 0x8DC9,
        0x7C26, 0x6C07, 0x5C64, 0x4C45, 0x3CA2, 0x2C83, 0x1CE0, 0x0CC1,
        0xEF1F, 0xFF3E, 0xCF5D, 0xDF7C, 0xAF9B, 0xBFBA, 0x8FD9, 0x9FF8,
        0x6E17, 0x7E36, 0x4E55, 0x5E74, 0x2E93, 0x3EB2, 0x0ED1, 0x1EF0};
    while (n--) c = (uint16_t)(c << 8) ^ T[(uint8_t)(c >> 8) ^ *p++];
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
