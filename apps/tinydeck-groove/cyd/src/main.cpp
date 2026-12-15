// TinyDeck Groove, the touch surface (CYD). It keeps a mirror of the song the Cardputer owns and
// draws everything itself; the wire only carries events, so it stays smooth at any tempo.
//
//   BEAT  8 tracks x 16 steps: tap to toggle, drag to paint, hold for accent / rolls; pads flash as
//         they play. Tap a track name to select it, hold it to mute.
//   NOTE  piano roll for the selected melodic track (bass, lead, chords), always in key.
//   FX    XY pad: left low-pass, right high-pass, up adds space (delay + reverb); stutter, crush, dice.
//   MIX   eight faders with live meters, mute and solo.
//   Top bar: play, tempo (drag sideways), the pattern (tap: a picker with all eight), the views.
//
// Boards: the classic CYD (ESP32-2432S028: resistive touch, calibrated once) and the CYD-S3 (Hosyond ESP32-S3
// 2.8" IPS, -DCYD_S3: capacitive touch, link on IO43/44 either way round, the panel set up like TinyDeck
// Home's by home/tinydeck-home/boards/cyd_s3_board.h). Every target is big enough for a finger.
#include "tdk_return_cyd.h"
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Preferences.h>
#include "groove.h"

// ---------------------------------------------------------------- display
#ifdef CYD_S3
#include "cyd_s3_board.h"
class LGFX : public cyds3::Device {
public:
    LGFX() : cyds3::Device(80000000) {}
};
static cyds3::Link s3link;   // the link's two pins, whichever way round they are
static int baseRot() { return cyds3::rotation(); }
#else
class LGFX : public lgfx::LGFX_Device {
    lgfx::Panel_ILI9341 panel;
    lgfx::Bus_SPI bus;
    lgfx::Light_PWM light;

public:
    LGFX()
    {
        auto b = bus.config();
        b.spi_host = SPI2_HOST;
        b.spi_mode = 0;
        b.freq_write = 40000000;   // (raised after a readback check in setup)
        b.freq_read = 16000000;
        b.spi_3wire = false;
        b.use_lock = true;
        b.dma_channel = SPI_DMA_CH_AUTO;
        b.pin_sclk = 14;
        b.pin_mosi = 13;
        b.pin_miso = 12;
        b.pin_dc = 2;
        bus.config(b);
        panel.setBus(&bus);
        auto p = panel.config();
        p.pin_cs = 15;
        p.pin_rst = -1;
        p.pin_busy = -1;
        p.panel_width = 240;
        p.panel_height = 320;
        p.readable = true;
        p.invert = false;
        p.rgb_order = false;
        p.bus_shared = false;
        panel.config(p);
        auto l = light.config();
        l.pin_bl = 21;
        l.invert = false;
        l.freq = 12000;
        l.pwm_channel = 7;
        light.config(l);
        panel.setLight(&light);
        setPanel(&panel);
    }
};
static int baseRot() { return 3; }
#endif
static LGFX tft;
static Preferences prefs;
namespace F = lgfx::fonts;

constexpr int W = 320, H = 240;
static constexpr uint16_t RGB(int r, int g, int b)
{
    return (uint16_t)(((r < 0 ? 0 : r > 255 ? 255 : r) & 0xF8) << 8 | ((g < 0 ? 0 : g > 255 ? 255 : g) & 0xFC) << 3 | (b < 0 ? 0 : b > 255 ? 255 : b) >> 3);
}
// A deep night-blue studio: lit panels, soft text, colours that glow rather than shout.
constexpr uint16_t C_BG = RGB(11, 12, 22), C_SHADOW = RGB(4, 5, 10), C_PANEL = RGB(24, 26, 42), C_PANEL2 = RGB(34, 37, 58),
                   C_CARD = C_PANEL, C_CARD2 = C_PANEL2, C_LINE = RGB(52, 56, 84), C_TEXT = RGB(222, 226, 240),
                   C_TEXT_HI = RGB(246, 247, 255), C_DIM = RGB(146, 152, 182), C_FAINT = RGB(84, 90, 120),
                   C_ACC = RGB(124, 104, 255), C_RED = RGB(255, 82, 104), C_YEL = RGB(255, 198, 76), C_GRN = RGB(56, 216, 146);
// the tracks: warm drums, cool synths (tuned to sit together on this panel)
static const uint16_t TC[GV_TRACKS] = {RGB(255, 92, 108), RGB(255, 146, 76), RGB(255, 204, 90), RGB(150, 226, 108),
                                       RGB(62, 214, 198), RGB(78, 166, 255), RGB(154, 122, 255), RGB(240, 108, 204)};

static inline uint16_t mix565(uint16_t a, uint16_t b, int t)   // t 0..32
{
    uint32_t A = (a | (uint32_t)a << 16) & 0x07E0F81F, B = (b | (uint32_t)b << 16) & 0x07E0F81F;
    uint32_t C = ((A * (32 - t) + B * t) >> 5) & 0x07E0F81F;
    return (uint16_t)(C | C >> 16);
}
static inline uint16_t dim(uint16_t c, int pct) { return mix565(0, c, pct * 32 / 100); }
static inline uint16_t lighten(uint16_t c, int pct) { return mix565(c, 0xFFFF, pct * 32 / 100); }

// ---------------------------------------------------------------- link
static gv_song_t M;            // the mirror
static bool haveSong = false;
static int curStep = -1;
static uint8_t lvl[GV_TRACKS + 1], bands[GV_BANDS];
static uint32_t flashAt[GV_TRACKS];
static int flashStep[GV_TRACKS];
static char toastText[48];
static uint32_t toastUntil;

enum View { V_BEAT, V_NOTE, V_FX, V_MIX };
static View view = V_BEAT;

// ---- Beat Quest state, as the Cardputer last sent it
static gv_quest_t Q = {QM_STUDIO, 0, 0, VIEW_ALL, 0xFF};
static uint16_t ghost[GV_TRACKS];
static uint8_t ghostNote[GV_STEPS];
static uint8_t mapStars[GV_LESSONS];
static uint32_t doneAt;
static bool needBanner = false;
static bool trackOpen(int t) { return (Q.tracks >> t) & 1; }
static bool viewOpen(int v) { return (Q.views >> v) & 1; }
static bool gridMode() { return Q.mode == QM_STUDIO || Q.mode == QM_LESSON || (Q.mode == QM_CHALLENGE && Q.phase == QP_BUILD); }
static bool bannerMode() { return Q.mode == QM_LESSON || Q.mode == QM_CHALLENGE; }
static bool needFull = true, needTop = false, needGrid = false, needLabels = false;
static bool dirtyCell[GV_TRACKS][GV_STEPS];

static volatile bool shotPending;
static volatile int pendingView = -1, tapX = -1, tapY = -1;
static void send(uint8_t type, const void *p, int n)
{
    uint8_t buf[64];
    int len = gv_frame(buf, type, p, n);
    Serial.write(buf, len);
}
static void send1(uint8_t type, uint8_t a) { send(type, &a, 1); }

static void onFrame(uint8_t type, const uint8_t *p, int len)
{
    switch (type) {
        case GV_GLOBAL:
            if (len >= (int)sizeof(gv_global_t)) {
                bool rot = M.g.cyd_rot != ((const gv_global_t *)p)->cyd_rot;
                bool sel = M.g.sel != ((const gv_global_t *)p)->sel;
                bool mutes = M.g.mute != ((const gv_global_t *)p)->mute || M.g.solo != ((const gv_global_t *)p)->solo;
                memcpy(&M.g, p, sizeof(gv_global_t));
                if (rot) { tft.setRotation(M.g.cyd_rot ? baseRot() ^ 2 : baseRot()); needFull = true; }   // (3 <-> 1: turned round)
                needTop = true;
                if (sel || mutes) { needLabels = true; if (view == V_NOTE || view == V_MIX) needFull = true; }
                if (!haveSong) { haveSong = true; needFull = true; }
            }
            break;
        case GV_PATTERN:
            if (len >= 1 + (int)sizeof M.pat[0] && p[0] < GV_PATTERNS) {
                memcpy(M.pat[p[0]], p + 1, sizeof M.pat[0]);
                needGrid = true;
            }
            break;
        case GV_ALLPARAMS:
            if (len >= (int)sizeof M.prm) { memcpy(M.prm, p, sizeof M.prm); if (view == V_MIX) needFull = true; }
            break;
        case GV_STEP:
            if (len >= 5 && p[0] < GV_PATTERNS && p[1] < GV_TRACKS && p[2] < GV_STEPS) {
                M.pat[p[0]][p[1]][p[2]] = {p[3], p[4]};
                dirtyCell[p[1]][p[2]] = true;
            }
            break;
        case GV_PLAY:
            if (len >= 4) {
                int old = curStep;
                curStep = p[0];
                for (int t = 0; t < GV_TRACKS; t++) {
                    dirtyCell[t][curStep] = true;
                    if (old >= 0) dirtyCell[t][old] = true;
                    if ((p[2] >> t) & 1) { flashAt[t] = millis(); flashStep[t] = curStep; }
                }
                if (p[1] != M.g.pattern) { M.g.pattern = p[1]; needTop = true; }
            }
            break;
        case GV_METER:
            if (len >= GV_TRACKS + 1 + GV_BANDS) {
                memcpy(lvl, p, GV_TRACKS + 1);
                memcpy(bands, p + GV_TRACKS + 1, GV_BANDS);
            }
            break;
        case GV_PARAM:
            if (len >= 3 && p[0] < GV_TRACKS && p[1] < GV_PARAMS) M.prm[p[0]][p[1]] = p[2];
            break;
        case GV_QUEST:
            if (len >= (int)sizeof(gv_quest_t)) {
                gv_quest_t n;
                memcpy(&n, p, sizeof n);
                bool big = n.mode != Q.mode || n.phase != Q.phase || n.views != Q.views || n.tracks != Q.tracks ||
                           n.highlight != Q.highlight || n.lesson != Q.lesson || n.unlocked != Q.unlocked;
                if (n.mode == QM_DONE && Q.mode != QM_DONE) doneAt = millis();
                Q = n;
                if (!viewOpen(view)) view = V_BEAT;
                if (Q.mode == QM_LESSON && Q.views == VIEW_BEAT) view = V_BEAT;
                if (big) needFull = true;
                else needBanner = true;
            }
            break;
        case GV_GHOST:
            if (len >= GV_TRACKS * 2 + GV_STEPS) {
                for (int t = 0; t < GV_TRACKS; t++) ghost[t] = p[t * 2] | p[t * 2 + 1] << 8;
                memcpy(ghostNote, p + GV_TRACKS * 2, GV_STEPS);
                needGrid = true;
            }
            break;
        case GV_MAP:
            if (len >= GV_LESSONS) { memcpy(mapStars, p, GV_LESSONS); if (Q.mode == QM_MAP || Q.mode == QM_HOME) needFull = true; }
            break;
        case 0x7E:   // a PC test harness: 1 screenshot, 2 view, 3 tap at x, y
            if (len >= 1 && p[0] == 1) shotPending = true;
            else if (len >= 2 && p[0] == 2) { pendingView = p[1]; }
            else if (len >= 5 && p[0] == 3) { tapX = p[1] | p[2] << 8; tapY = p[3] | p[4] << 8; }
            break;
        case GV_TOAST: {
            int n = len < 47 ? len : 47;
            memcpy(toastText, p, n);
            toastText[n] = 0;
            toastUntil = millis() + 1600;
            break;
        }
    }
}

static void pollLink()
{
    static gv_parser_t ps;
    while (Serial.available()) {
        uint8_t type;
        const uint8_t *pl;
        int len;
        uint8_t c = (uint8_t)Serial.read();
        tdk_home_feed(c);
        if (gv_feed(&ps, c, &type, &pl, &len)) {
#ifdef CYD_S3
            s3link.heard();
#endif
            onFrame(type, pl, len);
        }
    }
}

// ---------------------------------------------------------------- touch
#ifdef CYD_S3
// capacitive (FT6336): the first finger, in screen coordinates (LovyanGFX applies the rotation)
static bool calOk = true;
static bool touchXY(int *x, int *y)
{
    cyds3::Touch t = cyds3::read_touch(tft);
    if (!t.n) return false;
    *x = t.x[0], *y = t.y[0];
    return true;
}
#else
// ---------------------------------------------------------------- touch (XPT2046, bit-banged)
constexpr int T_CLK = 25, T_MOSI = 32, T_MISO = 39, T_CS = 33, T_IRQ = 36;
static float cal[6];
static bool calOk = false;

static int xpt(uint8_t cmd)
{
    digitalWrite(T_CS, LOW);
    for (int i = 7; i >= 0; i--) {
        digitalWrite(T_MOSI, (cmd >> i) & 1);
        digitalWrite(T_CLK, HIGH);
        delayMicroseconds(1);
        digitalWrite(T_CLK, LOW);
        delayMicroseconds(1);
    }
    uint32_t v = 0;
    for (int i = 0; i < 16; i++) {
        digitalWrite(T_CLK, HIGH);
        delayMicroseconds(1);
        v = v << 1 | digitalRead(T_MISO);
        digitalWrite(T_CLK, LOW);
        delayMicroseconds(1);
    }
    digitalWrite(T_CS, HIGH);
    if (v & 0x8000) return -1;
    return (v >> 3) & 0xFFF;
}

static int med3(int a, int b, int c) { return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b)); }

// Raw sample; false when not pressed. A press reads as on/off bursts on this panel, so a lift only
// counts after 50 ms without contact.
static bool touchRaw(int *rx, int *ry)
{
    static uint32_t lastDown = 0;
    static int px, py;
    int z1 = xpt(0xB0), z2 = xpt(0xC0);
    int z = (z1 > 0 && z2 >= 0) ? z1 + 4095 - z2 : 0;
    if (z > 350) {
        int v[3], w[3];
        xpt(0xD0);
        for (int i = 0; i < 3; i++) v[i] = xpt(0xD0);
        xpt(0x90);
        for (int i = 0; i < 3; i++) w[i] = xpt(0x90);
        int x = med3(v[0], v[1], v[2]), y = med3(w[0], w[1], w[2]);
        if (x > 0 && y > 0 && x < 4095 && y < 4095) { px = x; py = y; lastDown = millis(); }
    }
    xpt(0x80);
    *rx = px;
    *ry = py;
    return lastDown && millis() - lastDown < 50;
}

static bool touchXY(int *x, int *y)
{
    int rx, ry;
    if (!touchRaw(&rx, &ry)) return false;
    float fx = cal[0] * rx + cal[1] * ry + cal[2], fy = cal[3] * rx + cal[4] * ry + cal[5];
    if (M.g.cyd_rot) { fx = W - 1 - fx; fy = H - 1 - fy; }   // calibrated the normal way up
    *x = constrain((int)fx, 0, W - 1);
    *y = constrain((int)fy, 0, H - 1);
    return true;
}

static void calibrate()
{
    const int sx[3] = {30, 290, 160}, sy[3] = {30, 120, 210};
    int rx[3], ry[3];
    for (int i = 0; i < 3; i++) {
        tft.fillScreen(C_BG);
        tft.setTextDatum(middle_center);
        tft.setFont(&F::FreeSansBold9pt7b);
        tft.setTextColor(C_TEXT);
        tft.drawString("Touch the cross", W / 2, i == 2 ? 70 : 170);
        tft.setFont(&F::Font2);
        tft.setTextColor(C_DIM);
        tft.drawString("microDeck Groove - touch setup", W / 2, i == 2 ? 92 : 192);
        tft.drawFastHLine(sx[i] - 14, sy[i], 29, C_ACC);
        tft.drawFastVLine(sx[i], sy[i] - 14, 29, C_ACC);
        tft.drawCircle(sx[i], sy[i], 7, C_ACC);
        int x, y;
        while (touchRaw(&x, &y)) delay(10);
        while (!touchRaw(&x, &y)) delay(10);
        long ax = 0, ay = 0;
        int n = 0;
        uint32_t t0 = millis();
        while (millis() - t0 < 350) {
            if (touchRaw(&x, &y)) { ax += x; ay += y; n++; }
            delay(12);
        }
        rx[i] = n ? ax / n : x;
        ry[i] = n ? ay / n : y;
        while (touchRaw(&x, &y)) delay(10);
        delay(150);
    }
    double d = (double)(rx[0] - rx[2]) * (ry[1] - ry[2]) - (double)(rx[1] - rx[2]) * (ry[0] - ry[2]);
    if (fabs(d) < 1000) return;
    auto solve = [&](const int *s, float *o) {
        double a = ((s[0] - s[2]) * (double)(ry[1] - ry[2]) - (s[1] - s[2]) * (double)(ry[0] - ry[2])) / d;
        double b = ((s[1] - s[2]) * (double)(rx[0] - rx[2]) - (s[0] - s[2]) * (double)(rx[1] - rx[2])) / d;
        o[0] = a; o[1] = b; o[2] = s[2] - a * rx[2] - b * ry[2];
    };
    solve(sx, cal);
    solve(sy, cal + 3);
    prefs.putBytes("cal", cal, sizeof cal);
    calOk = true;
}

#endif

// ---------------------------------------------------------------- layout
constexpr int PAT_X = 92, PAT_W = 48, TAB_X = 140, TAB_W = 45;   // the top bar: the pattern key, the view tabs (finger sized)
static bool picker = false;   // the pattern picker is open (over the grid)
constexpr int TOP = 26, ROW_H = 23, GRID_Y = TOP, LAB_W = 42, CELL_X = 44, CELL_P = 17, STRIP_Y = GRID_Y + 8 * ROW_H + 2;
static int noteBase[GV_TRACKS] = {0, 0, 0, 0, 0, 0, 5, 0};

static int selTrack() { return M.g.sel & 7; }
static const gv_step_t &stepAt(int t, int s) { return M.pat[M.g.pattern][t][s]; }

static LGFX_Sprite cell(&tft), strip(&tft);

// ---------------------------------------------------------------- drawing helpers
// A rounded rectangle filled with a vertical gradient (top colour to bottom colour).
static void gradRR(LovyanGFX *d, int x, int y, int w, int h, int r, uint16_t top, uint16_t bot)
{
    if (w <= 0 || h <= 0) return;
    if (r * 2 > h) r = h / 2;
    if (r * 2 > w) r = w / 2;
    for (int i = 0; i < h; i++) {
        int inset = 0;
        if (i < r) { float dy = r - i - 0.5f; inset = r - (int)(sqrtf((float)(r * r) - dy * dy) + 0.5f); }
        else if (i >= h - r) { float dy = i - (h - r) + 0.5f; inset = r - (int)(sqrtf((float)(r * r) - dy * dy) + 0.5f); }
        d->drawFastHLine(x + inset, y + i, w - 2 * inset, mix565(top, bot, h > 1 ? i * 32 / (h - 1) : 0));
    }
}
// A raised panel: a soft shadow, a gently lit body and a bright top edge.
static void panel(LovyanGFX *d, int x, int y, int w, int h, int r, uint16_t c, bool shadow = true)
{
    if (shadow) d->fillRoundRect(x, y + 2, w, h, r, C_SHADOW);
    gradRR(d, x, y, w, h, r, lighten(c, 9), mix565(c, C_SHADOW, 7));
    if (w > 2 * r) d->drawFastHLine(x + r, y, w - 2 * r, lighten(c, 26));
}
// A lit, glossy button in a colour: brighter at the top, a sheen across the upper half.
static void glossy(LovyanGFX *d, int x, int y, int w, int h, int r, uint16_t c, bool shadow = true)
{
    if (shadow) d->fillRoundRect(x, y + 2, w, h, r, C_SHADOW);
    gradRR(d, x, y, w, h, r, lighten(c, 30), mix565(c, 0, 7));
    if (w > 2 * r) d->drawFastHLine(x + r, y, w - 2 * r, lighten(c, 60));
}
static void starShape(LovyanGFX *d, int cx, int cy, int r, uint16_t c)
{
    d->fillTriangle(cx, cy - r, cx + r * 6 / 10, cy + r * 8 / 10, cx - r * 6 / 10, cy + r * 8 / 10, c);
    d->fillTriangle(cx - r, cy - r / 4, cx + r, cy - r / 4, cx, cy + r * 6 / 10, c);
}
// a gold star with a darker rim and a highlight
static void goldStar(LovyanGFX *d, int cx, int cy, int r, bool lit)
{
    if (!lit) { starShape(d, cx, cy, r, C_PANEL2); starShape(d, cx, cy, r * 7 / 10, C_PANEL); return; }
    starShape(d, cx, cy + 1, r, RGB(120, 70, 10));
    starShape(d, cx, cy, r, RGB(255, 186, 40));
    starShape(d, cx, cy - r / 6, r * 6 / 10, RGB(255, 226, 120));
}
static void lockIcon(LovyanGFX *d, int x, int y, uint16_t c)
{
    d->drawRoundRect(x - 3, y - 7, 7, 9, 3, c);
    d->drawRoundRect(x - 2, y - 6, 5, 7, 2, c);
    d->fillRoundRect(x - 5, y - 1, 11, 8, 2, c);
}

// ---------------------------------------------------------------- top bar
static void drawTop()
{
    gradRR(&tft, 0, 0, W, TOP, 0, RGB(26, 28, 46), RGB(16, 17, 30));
    tft.drawFastHLine(0, TOP - 1, W, RGB(40, 43, 68));
    // play / stop
    if (M.g.playing) glossy(&tft, 3, 3, 38, 19, 6, C_GRN, false);
    else panel(&tft, 3, 3, 38, 19, 6, C_PANEL2, false);
    if (M.g.playing) tft.fillRoundRect(17, 8, 10, 10, 2, RGB(10, 40, 26));
    else tft.fillTriangle(17, 7, 17, 18, 27, 12, C_TEXT);
    // tempo (drag sideways to change)
    tft.setFont(&F::Font2);
    tft.setTextDatum(middle_center);
    tft.setTextColor(C_TEXT);
    tft.drawString(String(M.g.bpm), 64, 10);
    tft.setFont(&F::Font0);
    tft.setTextColor(M.g.rec ? C_RED : C_FAINT);
    tft.drawString(M.g.rec ? "REC" : "BPM", 64, 21);
    if (M.g.rec) tft.fillCircle(78, 21, 2, C_RED);
    // the pattern: one key (A..H); a queued one shows after an arrow. Tap: the picker
    {
        bool queued = M.g.next != M.g.pattern && M.g.next < 8;
        int x = PAT_X + 2, w = PAT_W - 4;
        if (picker) glossy(&tft, x, 3, w, 20, 6, C_TEXT_HI, false);
        else glossy(&tft, x, 3, w, 20, 6, C_ACC, false);
        tft.setFont(&F::Font2);
        tft.setTextDatum(middle_center);
        tft.setTextColor(picker ? RGB(20, 22, 40) : C_TEXT_HI);
        char b[8];
        snprintf(b, sizeof b, queued ? "%c>%c" : "%c", 'A' + M.g.pattern, 'A' + M.g.next);
        tft.drawString(b, x + w / 2 - (queued ? 0 : 4), 13);
        if (queued) tft.drawRoundRect(x, 3, w, 20, 6, C_YEL);
        else tft.fillTriangle(x + w - 13, 11, x + w - 7, 11, x + w - 10, 15, picker ? RGB(20, 22, 40) : C_TEXT);   // a small chevron
    }
    // views: a segmented control
    static const char *const V[4] = {"BEAT", "NOTE", "FX", "MIX"};
    gradRR(&tft, TAB_X, 3, 4 * TAB_W - 2, 20, 6, RGB(14, 15, 26), RGB(20, 22, 36));
    tft.setFont(&F::Font2);
    for (int i = 0; i < 4; i++) {
        int x = TAB_X + i * TAB_W;
        bool on = view == i;
        if (!viewOpen(i)) { lockIcon(&tft, x + TAB_W / 2, 13, C_FAINT); continue; }
        if (on) glossy(&tft, x + 1, 4, TAB_W - 4, 18, 5, C_TEXT_HI, false);
        tft.setTextColor(on ? RGB(20, 22, 40) : C_DIM);
        tft.drawString(V[i], x + TAB_W / 2 - 1, 13);
    }
}

// ---------------------------------------------------------------- the pattern picker
// Eight big keys over the grid, each with a tiny view of its beat. Tap one to switch (while playing it
// takes over at the end of the bar, as from the keyboard); tap anywhere else to close.
constexpr int PK_X = 16, PK_Y = TOP + 32, PK_W = 66, PK_H = 70, PK_GX = 8, PK_GY = 10;
static void drawPicker()
{
    tft.fillRect(0, TOP, W, H - TOP, C_BG);
    panel(&tft, 8, TOP + 6, W - 16, H - TOP - 12, 12, C_PANEL);
    tft.setTextDatum(middle_left);
    tft.setFont(&F::FreeSansBold9pt7b);
    tft.setTextColor(C_TEXT_HI);
    tft.drawString("Patterns", PK_X + 2, TOP + 19);
    tft.setFont(&F::Font0);
    tft.setTextDatum(middle_right);
    tft.setTextColor(C_DIM);
    tft.drawString(M.g.playing ? "switches at the end of the bar" : "tap one to edit it", W - PK_X - 2, TOP + 19);
    for (int i = 0; i < 8; i++) {
        int x = PK_X + (i % 4) * (PK_W + PK_GX), y = PK_Y + (i / 4) * (PK_H + PK_GY);
        bool cur = i == M.g.pattern, next = i == M.g.next && M.g.next != M.g.pattern;
        if (cur) glossy(&tft, x, y, PK_W, PK_H, 10, C_ACC);
        else panel(&tft, x, y, PK_W, PK_H, 10, C_PANEL2);
        if (next) { tft.drawRoundRect(x, y, PK_W, PK_H, 10, C_YEL); tft.drawRoundRect(x + 1, y + 1, PK_W - 2, PK_H - 2, 9, C_YEL); }
        tft.setTextDatum(middle_center);
        tft.setFont(&F::FreeSansBold12pt7b);
        tft.setTextColor(cur ? C_TEXT_HI : C_TEXT);
        tft.drawString(String((char)('A' + i)), x + PK_W / 2, y + 18);
        // the beat, small: 16 steps x 8 tracks, each step a dot in its track's colour
        int used = 0;
        for (int t = 0; t < GV_TRACKS; t++)
            for (int st = 0; st < GV_STEPS; st++) {
                bool on = M.pat[i][t][st].f & ST_ON;
                used += on;
                tft.fillRect(x + 9 + st * 3, y + 34 + t * 3, 2, 2, on ? TC[t] : mix565(cur ? C_ACC : C_PANEL2, C_BG, 10));
            }
        if (!used) {
            tft.setFont(&F::Font0);
            tft.setTextColor(cur ? C_TEXT : C_FAINT);
            tft.drawString("empty", x + PK_W / 2, y + 46);
        }
    }
}
static int pickerAt(int x, int y)
{
    for (int i = 0; i < 8; i++) {
        int px = PK_X + (i % 4) * (PK_W + PK_GX), py = PK_Y + (i / 4) * (PK_H + PK_GY);
        // each key's touch area reaches half way into the gaps around it
        if (x >= px - PK_GX / 2 && x < px + PK_W + PK_GX / 2 && y >= py - PK_GY / 2 && y < py + PK_H + PK_GY / 2) return i;
    }
    return -1;
}
static void openPicker(bool on)
{
    picker = on;
    needFull = true;
}

// ---------------------------------------------------------------- the strip: spectrum, lesson banner, toast
static void toastBox(int sh, uint16_t edge)
{
    if (!(toastText[0] && millis() < toastUntil)) return;
    strip.fillRoundRect(40, 3, 240, sh - 4, 9, C_SHADOW);
    gradRR(&strip, 40, 1, 240, sh - 4, 9, RGB(44, 47, 74), RGB(30, 32, 52));
    strip.drawRoundRect(40, 1, 240, sh - 4, 9, edge);
    strip.setFont(&F::Font2);
    strip.setTextDatum(middle_center);
    strip.setTextColor(C_TEXT_HI);
    strip.drawString(toastText, W / 2, sh / 2 - 1);
}

static void drawBanner()
{
    strip.fillScreen(C_BG);
    int sh = H - STRIP_Y;
    panel(&strip, 2, 1, W - 4, sh - 3, 7, C_PANEL, false);
    int bx = W - 4;   // where the buttons start
    if (Q.mode == QM_CHALLENGE && Q.phase == QP_BUILD) bx = 150;
    else if (Q.phase == QP_TALK || Q.phase == QP_TASK) bx = 258;
    int pw = (bx - 4) * Q.progress / 100;
    if (pw > 6) gradRR(&strip, 2, 1, pw, sh - 3, 7, RGB(34, 70, 60), RGB(22, 48, 42));
    strip.setFont(&F::Font0);
    strip.setTextDatum(middle_left);
    strip.setTextColor(C_TEXT_HI);
    strip.drawString(Q.phase == QP_TALK && Q.mode == QM_LESSON ? "Beep is talking (small screen)" : Q.goal, 9, sh / 2 - 1);
    auto btn = [&](int x, int w, const char *t, uint16_t c) {
        glossy(&strip, x, 3, w, sh - 8, 6, c, false);
        strip.setTextDatum(middle_center);
        strip.setTextColor(RGB(16, 18, 30));
        strip.drawString(t, x + w / 2, sh / 2 - 1);
    };
    if (Q.mode == QM_CHALLENGE && Q.phase == QP_BUILD) {
        btn(152, 52, "LISTEN", RGB(150, 160, 200));
        btn(206, 46, "HINT", C_YEL);
        btn(254, 62, "CHECK", C_GRN);
    } else if (Q.mode == QM_LESSON && Q.phase == QP_TALK) btn(258, 58, "NEXT >", C_GRN);
    else if (Q.mode == QM_LESSON) btn(258, 58, "HINT", C_YEL);
    toastBox(sh, C_YEL);
    strip.pushSprite(0, STRIP_Y);
}

static uint8_t peak[GV_BANDS];
static void drawStrip()
{
    if (!strip.getBuffer()) return;
    if (bannerMode()) { drawBanner(); return; }
    strip.fillScreen(C_BG);
    int sh = H - STRIP_Y;
    // master level: a rounded meter under the labels, green to amber to red
    int mw = LAB_W - 8, ml = lvl[GV_TRACKS] * mw / 255;
    gradRR(&strip, 4, 10, mw, 8, 4, RGB(10, 11, 20), RGB(22, 24, 38));
    for (int i = 0; i < ml; i++) {
        uint16_t c = i < mw * 6 / 10 ? C_GRN : i < mw * 85 / 100 ? C_YEL : C_RED;
        strip.drawFastVLine(4 + i, 11, 6, i == ml - 1 ? lighten(c, 50) : c);
    }
    // the spectrum: rounded bars, cool to warm, with a falling peak and a faint reflection
    for (int b = 0; b < GV_BANDS; b++) {
        int x = CELL_X + b * CELL_P, bw = CELL_P - 3;
        int h = bands[b] * 22 / 255;
        if (h >= peak[b]) peak[b] = h; else if (peak[b] > 0) peak[b]--;
        uint16_t c = mix565(RGB(70, 150, 255), RGB(255, 90, 170), b * 2);
        if (h > 0) gradRR(&strip, x, 24 - h, bw, h, 2, lighten(c, 35), mix565(c, 0, 10));
        strip.drawFastHLine(x, 24 - peak[b] - 1, bw, lighten(c, 45));
        if (h > 1) strip.drawFastHLine(x, 25, bw, mix565(C_BG, c, 8));
    }
    (void)sh;
    toastBox(sh, TC[selTrack()]);
    strip.pushSprite(0, STRIP_Y);
}

// ---------------------------------------------------------------- BEAT and NOTE cells
static const char *noteName(int t, int deg)
{
    static char b[8];
    if (t == TR_CHORD) {
        static const char *const R[7] = {"I", "II", "III", "IV", "V", "VI", "VII"};
        int d = ((deg % 7) + 7) % 7;
        snprintf(b, sizeof b, "%s%s", R[d], deg >= 7 ? "'" : "");
        return b;
    }
    int oct = t == TR_BASS ? 2 : 3;
    int m = 12 * (oct + 1 + (M.g.octave[t - TR_BASS] - 4)) + M.g.key + gv_degree_semis(M.g.scale, deg);
    snprintf(b, sizeof b, "%s%d", GV_KEY_NAMES[m % 12], m / 12 - 1);
    return b;
}

static void drawCell(int row, int s)
{
    int t = view == V_BEAT ? row : selTrack();
    const gv_step_t &st = stepAt(t, s);
    uint16_t tc = TC[t];
    bool beat4 = (s / 4) % 2 == 0;
    bool on;
    if (view == V_BEAT) on = st.f & ST_ON;
    else on = (st.f & ST_ON) && st.n == noteBase[t] + (7 - row);
    bool head = s == curStep && M.g.playing;
    bool open = trackOpen(t);
    bool isGhost = !on && ((ghost[t] >> s) & 1) && (view == V_BEAT || ghostNote[s] == noteBase[t] + (7 - row));
    const int cw = CELL_P - 2, ch = ROW_H - 2;
    cell.fillScreen(C_BG);
    // the lane: each track's row is tinted with its colour, beats grouped in fours
    uint16_t lane = mix565(C_BG, tc, beat4 ? 5 : 3);
    if (view == V_NOTE) lane = mix565(C_BG, tc, ((7 - row + noteBase[t]) % 7 == 0) ? 6 : (beat4 ? 4 : 2));
    if (head) lane = mix565(lane, C_TEXT, 6);
    if (on) {
        bool muted = view == V_BEAT && (M.g.solo ? !((M.g.solo >> t) & 1) : (M.g.mute >> t) & 1);
        uint16_t c = (st.f & ST_ACCENT) ? lighten(tc, 12) : mix565(tc, C_BG, 6);
        if (muted) c = mix565(tc, C_BG, 22);
        uint16_t top = lighten(c, 30), bot = mix565(c, 0, 8);
        // flash while it plays
        if (flashStep[t] == s) {
            uint32_t age = millis() - flashAt[t];
            if (age < 220) { int k = (int)(220 - age) * 26 / 220; top = mix565(top, 0xFFFF, k); bot = mix565(bot, 0xFFFF, k * 2 / 3); }
        }
        gradRR(&cell, 0, 0, cw, ch, 4, top, bot);
        cell.drawFastHLine(3, 0, cw - 6, lighten(top, 40));                       // the gloss
        if (st.f & ST_ACCENT) cell.fillRoundRect(3, 2, cw - 6, 2, 1, 0xFFFF);
        int r = gv_ratchet(st.f);
        for (int k = 0; k < r && r > 1; k++) cell.fillCircle(4 + k * 3, ch - 4, 1, RGB(20, 20, 30));
        if (st.f & ST_SLIDE) cell.drawLine(2, ch - 3, cw - 3, ch - 7, RGB(20, 20, 30));
        if (view == V_BEAT && gv_is_melodic(t)) {   // which note, small
            cell.setFont(&F::Font0);
            cell.setTextDatum(middle_center);
            cell.setTextColor(RGB(16, 16, 28));
            cell.drawString(String(st.n % 10), cw / 2, ch / 2 + 1);
        }
    } else {
        gradRR(&cell, 0, 0, cw, ch, 4, lighten(lane, 5), lane);
        if (view == V_NOTE && (st.f & ST_ON)) cell.fillRect(3, ch / 2, cw - 6, 1, mix565(C_BG, tc, 16));   // a note elsewhere in this step
        if (s % 4 == 0) cell.fillCircle(cw / 2, ch - 4, 1, mix565(lane, C_TEXT, 6));
    }
    if (head && !on) cell.drawRoundRect(0, 0, cw, ch, 4, mix565(C_BG, C_TEXT, 14));
    if (isGhost) {   // a target: breathing outline in the track's colour
        int ph = (millis() / 12) % 64, k = ph < 32 ? ph : 63 - ph;
        uint16_t gc = mix565(mix565(C_BG, tc, 12), tc, k);
        gradRR(&cell, 2, 2, cw - 4, ch - 4, 3, mix565(lane, tc, k / 4 + 2), mix565(lane, tc, k / 6));
        cell.drawRoundRect(0, 0, cw, ch, 4, gc);
        cell.drawRoundRect(1, 1, cw - 2, ch - 2, 3, gc);
    }
    if (!open) {   // not part of this lesson yet: faded
        uint16_t *b = (uint16_t *)cell.getBuffer();
        for (int i = 0; i < cw * ch; i++) {
            uint16_t v = (uint16_t)(b[i] >> 8 | b[i] << 8);
            v = mix565(C_BG, v, 9);
            b[i] = (uint16_t)(v >> 8 | v << 8);
        }
    }
    cell.pushSprite(CELL_X + s * CELL_P, GRID_Y + row * ROW_H);
}

static void drawLabels()
{
    for (int r = 0; r < 8; r++) {
        int y = GRID_Y + r * ROW_H;
        tft.fillRect(0, y, LAB_W, ROW_H - 1, C_BG);
        if (view == V_BEAT) {
            int t = r;
            bool muted = M.g.solo ? !((M.g.solo >> t) & 1) : (M.g.mute >> t) & 1;
            bool sel = t == selTrack();
            uint16_t c = TC[t];
            if (!trackOpen(t)) c = mix565(C_BG, c, 10), sel = false, muted = true;
            if (sel) glossy(&tft, 1, y, LAB_W - 2, ROW_H - 2, 5, c, false);
            else {
                gradRR(&tft, 1, y, LAB_W - 2, ROW_H - 2, 5, RGB(30, 32, 50), RGB(22, 24, 38));
                tft.fillRoundRect(3, y + 4, 3, ROW_H - 10, 1, muted ? C_FAINT : c);
            }
            tft.setFont(&F::Font0);
            tft.setTextDatum(middle_center);
            tft.setTextColor(sel ? RGB(16, 16, 28) : muted ? C_FAINT : C_TEXT);
            tft.drawString(GV_TRACK_NAMES[t], LAB_W / 2 + 2, y + (ROW_H - 2) / 2);
            if ((M.g.solo >> t) & 1) tft.fillCircle(LAB_W - 6, y + 4, 2, C_YEL);
        } else {
            int t = selTrack();
            int deg = noteBase[t] + (7 - r);
            bool root = ((deg % 7) + 7) % 7 == 0;
            if (root) gradRR(&tft, 1, y, LAB_W - 2, ROW_H - 2, 5, mix565(C_BG, TC[t], 16), mix565(C_BG, TC[t], 10));
            else gradRR(&tft, 1, y, LAB_W - 2, ROW_H - 2, 5, RGB(30, 32, 50), RGB(22, 24, 38));
            tft.setFont(&F::Font0);
            tft.setTextDatum(middle_center);
            tft.setTextColor(root ? C_TEXT_HI : C_TEXT);
            tft.drawString(noteName(t, deg), LAB_W / 2, y + (ROW_H - 2) / 2);
            if (r == 0) tft.fillTriangle(LAB_W - 7, y + 6, LAB_W - 3, y + 6, LAB_W - 5, y + 2, C_DIM);
            if (r == 7) tft.fillTriangle(LAB_W - 7, y + ROW_H - 8, LAB_W - 3, y + ROW_H - 8, LAB_W - 5, y + ROW_H - 4, C_DIM);
        }
    }
}

static void drawGrid()
{
    drawLabels();
    if (view == V_NOTE && !gv_is_melodic(selTrack())) {
        tft.fillRect(CELL_X - 2, GRID_Y, W - CELL_X + 2, 8 * ROW_H, C_BG);
        panel(&tft, CELL_X + 6, GRID_Y + 40, W - CELL_X - 12, 132, 12, C_PANEL);
        tft.setFont(&F::FreeSansBold9pt7b);
        tft.setTextDatum(middle_center);
        tft.setTextColor(C_TEXT_HI);
        tft.drawString("Pick BASS, LEAD or CHORD", (W + CELL_X) / 2, GRID_Y + 66);
        tft.setFont(&F::Font2);
        tft.setTextColor(C_DIM);
        tft.drawString("tap one below, or press 6 7 8", (W + CELL_X) / 2, GRID_Y + 90);
        for (int i = 0; i < 3; i++) {
            int x = CELL_X + 20 + i * 86, t = TR_BASS + i;
            glossy(&tft, x, GRID_Y + 120, 76, 34, 9, TC[t]);
            tft.setTextColor(RGB(16, 16, 28));
            tft.drawString(GV_TRACK_NAMES[t], x + 38, GRID_Y + 137);
        }
        return;
    }
    for (int r = 0; r < 8; r++)
        for (int s = 0; s < GV_STEPS; s++) drawCell(r, s);
    memset(dirtyCell, 0, sizeof dirtyCell);
}

static void updateCells()
{
    if (view == V_NOTE && !gv_is_melodic(selTrack())) { memset(dirtyCell, 0, sizeof dirtyCell); return; }
    uint32_t now = millis();
    for (int t = 0; t < GV_TRACKS; t++)   // flashes fading
        if (flashStep[t] >= 0 && now - flashAt[t] < 260) dirtyCell[t][flashStep[t]] = true;
    static uint32_t lastGhost = 0;
    if (now - lastGhost > 50) {   // targets breathe
        lastGhost = now;
        for (int t = 0; t < GV_TRACKS; t++)
            for (int s = 0; s < GV_STEPS; s++)
                if ((ghost[t] >> s) & 1) dirtyCell[t][s] = true;
    }
    if (view == V_BEAT) {
        for (int t = 0; t < GV_TRACKS; t++)
            for (int s = 0; s < GV_STEPS; s++)
                if (dirtyCell[t][s]) drawCell(t, s);
    } else {
        int t = selTrack();   // the playhead marks every track's cell, so the selected one covers it
        for (int s = 0; s < GV_STEPS; s++)
            if (dirtyCell[t][s])
                for (int r = 0; r < 8; r++) drawCell(r, s);
    }
    memset(dirtyCell, 0, sizeof dirtyCell);
}

// ---------------------------------------------------------------- FX pad (drawn in 16-bit bands: smooth colour)
static LGFX_Sprite pad(&tft);
constexpr int PAD_X = 2, PAD_Y = TOP + 2, PAD_W = 232, PAD_H = 184, PAD_BAND = 46;
static int trailX[14], trailY[14], trailN = 0;
static bool padDown = false;
static uint32_t padLast = 0;
static bool crushOn = false, stutterOn = false;
static uint16_t padRow[PAD_H][PAD_W / 4 + 1];   // the background's colours, worked out once (every 4th pixel)
static bool padRowOk = false;

static void padBackground()
{
    if (padRowOk) return;
    for (int y = 0; y < PAD_H; y++)
        for (int i = 0; i <= PAD_W / 4; i++) {
            int x = i * 4;
            float fx = (float)x / PAD_W, fy = (float)y / PAD_H;
            // deep blue on the left (low-pass), magenta-orange on the right (high-pass), more light higher up
            int r = (int)(18 + 120 * fx * fx + 30 * (1 - fy) * fx);
            int g = (int)(22 + 40 * (1 - fx) * (1 - fy) + 30 * fx * (1 - fy) * 0.6f);
            int b = (int)(60 + 90 * (1 - fx) - 30 * fx + 40 * (1 - fy));
            float vig = 1 - 0.35f * ((fx - 0.5f) * (fx - 0.5f) * 2.2f + (fy - 0.5f) * (fy - 0.5f) * 2.2f);
            padRow[y][i] = RGB((int)(r * vig), (int)(g * vig), (int)(b * vig));
        }
    padRowOk = true;
}

static void drawPad()
{
    if (!pad.getBuffer()) return;
    padBackground();
    for (int by = 0; by < PAD_H; by += PAD_BAND) {
        int bh = PAD_BAND;
        uint16_t *buf = (uint16_t *)pad.getBuffer();
        for (int y = 0; y < bh; y++) {   // the gradient (interpolated across each 4 px)
            const uint16_t *row = padRow[by + y];
            for (int x = 0; x < PAD_W; x++) {
                uint16_t c = mix565(row[x >> 2], row[(x >> 2) + 1], (x & 3) * 8);
                buf[y * PAD_W + x] = (uint16_t)(c >> 8 | c << 8);
            }
        }
        // a fine grid
        for (int i = 1; i < 4; i++) {
            int gx = i * PAD_W / 4;
            for (int y = 0; y < bh; y += 2) pad.drawPixel(gx, y, RGB(90, 96, 140));
            int gy = i * PAD_H / 4 - by;
            if (gy >= 0 && gy < bh) for (int x = 0; x < PAD_W; x += 2) pad.drawPixel(x, gy, RGB(90, 96, 140));
        }
        pad.setFont(&F::Font0);
        pad.setTextColor(RGB(190, 196, 230));
        if (by == 0) { pad.setTextDatum(top_center); pad.drawString("SPACE", PAD_W / 2, 5); }
        if (by + bh >= PAD_H) {
            pad.setTextDatum(bottom_left);
            pad.drawString("< LOW-PASS", 6, bh - 4);
            pad.setTextDatum(bottom_right);
            pad.drawString("HIGH-PASS >", PAD_W - 6, bh - 4);
        }
        // the finger's trail and the glowing puck
        for (int i = 0; i < trailN; i++) {
            int age = trailN - i;
            int r = 10 - age * 10 / 15;
            if (r > 0) pad.fillCircle(trailX[i], trailY[i] - by, r, mix565(RGB(40, 30, 80), RGB(255, 120, 210), 30 - age * 2));
        }
        if (padDown && trailN) {
            int x = trailX[trailN - 1], y = trailY[trailN - 1] - by;
            pad.drawFastHLine(0, y, PAD_W, RGB(150, 140, 200));
            pad.drawFastVLine(x, 0, bh, RGB(150, 140, 200));
            pad.fillCircle(x, y, 19, RGB(70, 40, 90));
            pad.fillCircle(x, y, 16, RGB(140, 60, 150));
            pad.fillCircle(x, y, 13, RGB(255, 110, 200));
            pad.fillCircle(x - 3, y - 3, 6, RGB(255, 200, 240));
            pad.fillCircle(x - 4, y - 4, 2, 0xFFFF);
        }
        pad.pushSprite(PAD_X, PAD_Y + by);
    }
}

struct Btn { int x, y, w, h; const char *label; };
static const Btn FXB[4] = {
    {238, TOP + 2, 80, 44, "STUTTER"}, {238, TOP + 50, 80, 44, "STUT 1/8"}, {238, TOP + 98, 80, 44, "CRUSH"}, {238, TOP + 146, 80, 40, "DICE"},
};

static void drawFxButtons()
{
    static const uint16_t BC[4] = {RGB(255, 110, 200), RGB(255, 110, 200), RGB(255, 160, 70), RGB(110, 200, 255)};
    for (int i = 0; i < 4; i++) {
        const Btn &b = FXB[i];
        bool on = (i == 2 && crushOn) || (i < 2 && stutterOn);
        tft.fillRect(b.x, b.y, b.w, b.h + 2, C_BG);
        if (on) glossy(&tft, b.x, b.y, b.w, b.h, 9, BC[i]);
        else {
            panel(&tft, b.x, b.y, b.w, b.h, 9, C_PANEL2);
            tft.fillRoundRect(b.x + 6, b.y + b.h - 5, b.w - 12, 2, 1, mix565(C_PANEL2, BC[i], 18));
        }
        tft.setFont(&F::Font2);
        tft.setTextDatum(middle_center);
        tft.setTextColor(on ? RGB(20, 16, 30) : C_TEXT_HI);
        tft.drawString(b.label, b.x + b.w / 2, b.y + b.h / 2 - (i < 2 ? 5 : 1));
        if (i < 2) {
            tft.setFont(&F::Font0);
            tft.setTextColor(on ? RGB(60, 30, 60) : C_FAINT);
            tft.drawString("hold", b.x + b.w / 2, b.y + b.h / 2 + 9);
        }
    }
}

// ---------------------------------------------------------------- MIX
constexpr int MIX_W = 40, FAD_Y = TOP + 22, FAD_H = 132;
constexpr int MIX_BY = FAD_Y + FAD_H + 4, MIX_BH = 20;   // mute and solo, under the faders
static LGFX_Sprite fader(&tft);

static void drawStripMix(int t)
{
    if (!fader.getBuffer()) return;
    fader.fillScreen(C_BG);
    uint16_t c = TC[t];
    bool muted = (M.g.mute >> t) & 1, solo = (M.g.solo >> t) & 1;
    // the slot: a recessed groove with tick marks
    for (int k = 0; k <= 8; k++) fader.drawFastHLine(k % 4 == 0 ? 7 : 9, 8 + k * (FAD_H - 16) / 8, k % 4 == 0 ? 6 : 4, C_LINE);
    fader.fillRoundRect(16, 0, 7, FAD_H, 3, RGB(6, 7, 12));
    fader.drawRoundRect(16, 0, 7, FAD_H, 3, RGB(34, 36, 56));
    int v = M.prm[t][P_7_LEVEL];
    int y = FAD_H - 8 - v * (FAD_H - 16) / 127;
    uint16_t fc = muted ? C_FAINT : c;
    gradRR(&fader, 17, y + 8, 5, FAD_H - y - 9, 2, lighten(fc, 10), mix565(fc, C_BG, 14));
    // the cap: brushed metal with the track's colour line
    fader.fillRoundRect(5, y + 2, 28, 16, 4, C_SHADOW);
    gradRR(&fader, 5, y, 28, 16, 4, RGB(215, 218, 232), RGB(110, 114, 136));
    fader.drawFastHLine(8, y, 22, 0xFFFF);
    fader.fillRect(8, y + 7, 22, 2, fc);
    fader.pushSprite(t * MIX_W, FAD_Y);
    // name, mute, solo
    tft.setFont(&F::Font0);
    tft.setTextDatum(middle_center);
    tft.fillRect(t * MIX_W, TOP + 2, MIX_W, 16, C_BG);
    if (t == selTrack()) tft.fillRoundRect(t * MIX_W + 3, TOP + 15, MIX_W - 6, 2, 1, c);
    tft.setTextColor(t == selTrack() ? C_TEXT_HI : C_DIM);
    tft.drawString(GV_TRACK_NAMES[t], t * MIX_W + MIX_W / 2, TOP + 9);
    // mute above solo, each the channel's whole width (a finger's worth)
    int by = MIX_BY;
    tft.fillRect(t * MIX_W, by, MIX_W, H - by, C_BG);
    if (muted) glossy(&tft, t * MIX_W + 3, by, MIX_W - 6, MIX_BH, 6, C_RED, false);
    else panel(&tft, t * MIX_W + 3, by, MIX_W - 6, MIX_BH, 6, C_PANEL2, false);
    if (solo) glossy(&tft, t * MIX_W + 3, by + MIX_BH + 3, MIX_W - 6, MIX_BH, 6, C_YEL, false);
    else panel(&tft, t * MIX_W + 3, by + MIX_BH + 3, MIX_W - 6, MIX_BH, 6, C_PANEL2, false);
    tft.setFont(&F::Font2);
    tft.setTextColor(muted ? RGB(40, 10, 16) : C_DIM);
    tft.drawString("M", t * MIX_W + MIX_W / 2, by + MIX_BH / 2);
    tft.setTextColor(solo ? RGB(50, 34, 0) : C_DIM);
    tft.drawString("S", t * MIX_W + MIX_W / 2, by + MIX_BH + 3 + MIX_BH / 2);
}

static void drawMeters()
{
    const int seg = 4, nseg = (FAD_H - 4) / seg;
    for (int t = 0; t < GV_TRACKS; t++) {
        int x = t * MIX_W + 33, lit = lvl[t] * nseg / 255;
        for (int i = 0; i < nseg; i++) {   // LED segments, bottom up
            int y = FAD_Y + 2 + (nseg - 1 - i) * seg;
            uint16_t c = i < nseg * 6 / 10 ? C_GRN : i < nseg * 85 / 100 ? C_YEL : C_RED;
            tft.fillRect(x, y, 4, seg - 1, i < lit ? c : mix565(C_BG, c, 4));
        }
    }
}

// ---------------------------------------------------------------- Beat Quest screens
// Beep, the boombox coach: its speaker eyes thump with the music.
static void drawBeep(LovyanGFX *d, int x, int y, int k, int mood, int pulse, bool blink)
{
    uint16_t body = RGB(130, 112, 255), face = RGB(22, 24, 42);
    d->fillRoundRect(x + 14 * k, y - 6 * k, 34 * k, 10 * k, 5 * k, mix565(body, C_BG, 10));
    d->fillRoundRect(x + 18 * k, y - 3 * k, 26 * k, 6 * k, 3 * k, C_BG);
    gradRR(d, x, y, 62 * k, 46 * k, 9 * k, lighten(body, 25), mix565(body, 0, 8));
    gradRR(d, x + 4 * k, y + 4 * k, 54 * k, 38 * k, 7 * k, RGB(30, 33, 56), face);
    for (int e = 0; e < 2; e++) {
        int cx = x + (17 + e * 28) * k, cy = y + 18 * k;
        if (mood == 2) {
            for (int w = 0; w < 2 * k; w++) {
                d->drawLine(cx - 7 * k, cy + 3 * k + w, cx, cy - 4 * k + w, C_TEXT_HI);
                d->drawLine(cx, cy - 4 * k + w, cx + 7 * k, cy + 3 * k + w, C_TEXT_HI);
            }
        } else if (blink) {
            d->fillCircle(cx, cy, 10 * k, face);
            d->fillRect(cx - 7 * k, cy, 15 * k, 2 * k, C_TEXT_HI);
        } else {
            d->fillCircle(cx, cy, 10 * k, RGB(10, 10, 18));
            d->fillCircle(cx, cy, (6 + pulse) * k, RGB(70, 76, 110));
            d->fillCircle(cx, cy, (3 + pulse / 2) * k, RGB(200, 210, 255));
            d->fillCircle(cx - 2 * k, cy - 2 * k, k, 0xFFFF);
        }
    }
    d->fillRoundRect(x + 25 * k, y + 32 * k, 12 * k, (mood == 2 ? 7 : 3) * k, 2 * k, mood == 1 ? C_RED : C_TEXT_HI);
}

static LGFX_Sprite beepSpr(&tft);
static void animBeep(int x, int y, int k, int mood)
{
    if (!beepSpr.getBuffer()) { beepSpr.setColorDepth(16); beepSpr.createSprite(64 * k, 56 * k); }
    if (!beepSpr.getBuffer()) return;
    beepSpr.fillScreen(C_BG);
    int pulse = (lvl[TR_KICK] > lvl[GV_TRACKS] ? lvl[TR_KICK] : lvl[GV_TRACKS]) * 3 / 255;
    drawBeep(&beepSpr, 1, 8 * k, k, mood, pulse, (millis() % 3200) < 130);
    beepSpr.pushSprite(x, y - 8 * k);
}

struct Rect { int x, y, w, h; };
static const Rect HOME_BTN[3] = {{144, 64, 172, 44}, {144, 114, 172, 44}, {144, 164, 172, 44}};

static void drawHome()
{
    tft.fillScreen(C_BG);
    // a soft violet glow behind the logo
    for (int r = 70; r > 0; r -= 2) tft.fillCircle(232, 30, r, mix565(C_BG, RGB(70, 50, 160), (70 - r) / 10));
    tft.setTextDatum(top_left);
    tft.setFont(&F::Font2);
    tft.setTextColor(C_DIM);
    tft.drawString("microDeck", 146, 8);
    tft.setFont(&F::FreeSansBold12pt7b);
    tft.setTextColor(RGB(60, 40, 120));
    tft.drawString("GROOVE", 147, 27);
    tft.setTextColor(RGB(190, 170, 255));
    tft.drawString("GROOVE", 146, 25);
    static const char *const T[3] = {"BEAT QUEST", "COPY THAT BEAT", "STUDIO"};
    static const uint16_t C[3] = {RGB(140, 118, 255), RGB(255, 150, 76), RGB(80, 176, 255)};
    int done = 0;
    for (int i = 0; i < GV_LESSONS; i++) done += mapStars[i] > 0;
    char sub[3][32];
    snprintf(sub[0], 32, "learn to make beats  %d/%d", done, GV_LESSONS);
    snprintf(sub[1], 32, "train your ears");
    snprintf(sub[2], 32, "free play, all yours");
    for (int i = 0; i < 3; i++) {
        const Rect &r = HOME_BTN[i];
        panel(&tft, r.x, r.y, r.w, r.h, 11, C_PANEL);
        gradRR(&tft, r.x, r.y, 9, r.h, 4, lighten(C[i], 25), mix565(C[i], 0, 8));
        tft.setFont(&F::FreeSans9pt7b);   // drawn twice, a pixel apart: bold, but narrow enough to fit
        tft.setTextColor(C_TEXT_HI);
        tft.drawString(T[i], r.x + 16, r.y + 7);
        tft.drawString(T[i], r.x + 17, r.y + 7);
        tft.setFont(&F::Font0);
        tft.setTextColor(C_DIM);
        tft.drawString(sub[i], r.x + 17, r.y + 29);
    }
    // level and XP
    tft.setFont(&F::Font2);
    tft.setTextColor(RGB(255, 206, 92));
    tft.drawString(GV_LEVEL_TITLES[Q.level % 6], 8, 186);
    tft.setFont(&F::Font0);
    tft.setTextColor(C_DIM);
    tft.drawString(String("Level ") + (Q.level + 1) + "   " + Q.xp + " XP", 8, 204);
    gradRR(&tft, 8, 218, 134, 10, 5, RGB(10, 11, 20), RGB(26, 28, 44));
    int span = Q.next_xp - Q.level_xp;
    if (span > 0) {
        int w = 134 * (Q.xp - Q.level_xp) / span;
        if (w > 4) gradRR(&tft, 8, 218, w, 10, 5, RGB(255, 222, 120), RGB(230, 150, 30));
    }
}

// The quest map: one row per chapter, a node per lesson.
static int nodeX(int i)
{
    static const uint8_t first[4] = {0, 5, 10, 14};
    int c = GV_LESSON_CHAPTER[i];
    return 104 + (i - first[c]) * 50;
}
static int nodeY(int i) { return 52 + GV_LESSON_CHAPTER[i] * 47; }

static const uint16_t CHAPTER_C[4] = {RGB(255, 96, 112), RGB(255, 196, 88), RGB(80, 176, 255), RGB(160, 124, 255)};
static void drawNode(int i, bool pulse)
{
    int x = nodeX(i), y = nodeY(i);
    bool locked = i >= Q.unlocked, sel = i == Q.lesson;
    uint16_t c = locked ? C_PANEL2 : mapStars[i] ? CHAPTER_C[GV_LESSON_CHAPTER[i]] : C_ACC;
    tft.fillCircle(x, y, 20, C_BG);
    if (sel) {
        int ph = (millis() / 10) % 64, k = ph < 32 ? ph : 63 - ph;
        uint16_t rc = pulse ? mix565(C_TEXT_HI, C_YEL, k) : C_TEXT_HI;
        tft.drawCircle(x, y, 19, mix565(C_BG, rc, 14));
        tft.drawCircle(x, y, 18, rc);
        tft.drawCircle(x, y, 17, rc);
    }
    // a glossy bead
    tft.fillCircle(x, y + 1, 14, C_SHADOW);
    tft.fillCircle(x, y, 14, mix565(c, 0, 8));
    tft.fillCircle(x, y - 1, 12, c);
    tft.fillCircle(x - 1, y - 3, 8, lighten(c, 18));
    tft.fillCircle(x - 4, y - 6, 2, lighten(c, 55));
    tft.setFont(&F::Font2);
    tft.setTextDatum(middle_center);
    if (locked) lockIcon(&tft, x, y + 1, C_FAINT);
    else { tft.setTextColor(mapStars[i] ? RGB(20, 18, 30) : C_TEXT_HI); tft.drawString(String(i + 1), x, y + 1); }
    for (int k = 0; k < 3; k++) goldStar(&tft, x - 9 + k * 9, y + 21, 4, k < mapStars[i]);
}

static void drawMap()
{
    tft.fillScreen(C_BG);
    gradRR(&tft, 0, 0, W, 24, 0, RGB(26, 28, 46), RGB(16, 17, 30));
    tft.drawFastHLine(0, 23, W, RGB(40, 43, 68));
    tft.setFont(&F::FreeSansBold9pt7b);
    tft.setTextDatum(middle_left);
    tft.setTextColor(C_TEXT_HI);
    tft.drawString("BEAT QUEST", 8, 12);
    panel(&tft, 266, 3, 50, 18, 6, C_PANEL2, false);
    tft.setFont(&F::Font0);
    tft.setTextDatum(middle_center);
    tft.setTextColor(C_TEXT);
    tft.drawString("HOME", 291, 12);
    tft.setTextColor(RGB(255, 206, 92));
    tft.drawString(String(Q.xp) + " XP", 220, 12);
    for (int c = 0; c < 4; c++) {
        int y = 52 + c * 47;
        tft.fillRoundRect(4, y - 8, 3, 16, 1, CHAPTER_C[c]);
        tft.setTextDatum(middle_left);
        tft.setFont(&F::Font0);
        tft.setTextColor(C_TEXT);
        tft.drawString(String(c + 1) + " " + GV_CHAPTERS[c], 11, y);
    }
    for (int i = 0; i + 1 < GV_LESSONS; i++)   // the path
        if (GV_LESSON_CHAPTER[i] == GV_LESSON_CHAPTER[i + 1]) {
            bool open = i + 1 < Q.unlocked;
            uint16_t pc = open ? mix565(C_BG, CHAPTER_C[GV_LESSON_CHAPTER[i]], 14) : C_PANEL;
            tft.fillRoundRect(nodeX(i), nodeY(i) - 2, nodeX(i + 1) - nodeX(i), 5, 2, pc);
        }
    for (int i = 0; i < GV_LESSONS; i++) drawNode(i, false);
}

// The reward: stars pop in one by one, confetti, XP counting up (16-bit bands: no off-colour boxes).
static LGFX_Sprite fx8(&tft);
struct Bit { int16_t x, y, vx, vy; uint16_t c; };
static Bit confetti[36];

static void drawDoneStatic()
{
    tft.fillScreen(C_BG);
    tft.setTextDatum(middle_center);
    tft.setFont(&F::FreeSansBold9pt7b);
    tft.setTextColor(C_TEXT_HI);
    tft.drawString(Q.goal, W / 2, 128);
    if (Q.unlock[0]) {
        panel(&tft, 40, 146, 240, 22, 9, RGB(24, 56, 46), false);
        tft.setFont(&F::Font2);
        tft.setTextColor(C_GRN);
        tft.drawString(String("Unlocked: ") + Q.unlock, W / 2, 157);
    }
    panel(&tft, 6, 196, 120, 36, 11, C_PANEL2);
    glossy(&tft, 134, 196, 180, 36, 11, C_GRN);
    tft.setFont(&F::FreeSansBold9pt7b);
    tft.setTextColor(C_TEXT_HI);
    tft.drawString(Q.phase == QP_BUILD ? "HOME" : "MAP", 66, 214);   // a challenge ends in BUILD
    tft.setTextColor(RGB(10, 40, 26));
    tft.drawString("CONTINUE", 224, 214);
    for (auto &b : confetti) {
        static const uint16_t P[6] = {RGB(255, 96, 112), RGB(255, 196, 88), RGB(160, 236, 110), RGB(70, 220, 200), RGB(80, 176, 255), RGB(240, 110, 204)};
        b = {(int16_t)(random(W) * 16), (int16_t)(-random(120) * 16), (int16_t)(random(-30, 30)), (int16_t)(random(20, 70)), P[random(6)]};
    }
}

static void animDone()
{
    uint32_t t = millis() - doneAt;
    const int BH = 56;   // two bands of 56 rows
    if (!fx8.getBuffer()) { fx8.setColorDepth(16); fx8.createSprite(W, BH); }
    if (!fx8.getBuffer()) return;
    if (t < 3500)
        for (auto &b : confetti) { b.x += b.vx; b.y += b.vy; b.vy += 2; }
    for (int band = 0; band < 2; band++) {
        int oy = band * BH;
        fx8.fillScreen(C_BG);
        if (t < 3500)
            for (auto &b : confetti) {
                int px = b.x / 16, py = b.y / 16 - oy;
                if (py >= -3 && py < BH) fx8.fillRoundRect(px, py, 5, 3, 1, b.c);
            }
        for (int k = 0; k < 3; k++) {
            uint32_t at = 250 + k * 320;
            if (t < at) continue;
            int grow = (int)(t - at) / 8;
            int r = k == 1 ? 26 : 20;
            if (grow < 8) r = r * (6 + grow) / 10;   // pop: overshoot then settle
            else if (grow < 14) r = r * (14 - (grow - 8) / 2) / 12;
            goldStar(&fx8, 110 + k * 50, (k == 1 ? 46 : 54) - oy, r, k < Q.stars);
        }
        int xp = t < 1600 ? (int)(Q.xp_gain * (t / 1600.0f)) : Q.xp_gain;
        fx8.setFont(&F::FreeSansBold9pt7b);
        fx8.setTextDatum(middle_center);
        fx8.setTextColor(RGB(255, 206, 92));
        fx8.drawString(String("+") + xp + " XP", W / 2, 96 - oy);
        fx8.pushSprite(0, oy);
    }
    // level bar (static line under the title area)
    int span = Q.next_xp - Q.level_xp;
    gradRR(&tft, 60, 178, 200, 8, 4, RGB(10, 11, 20), RGB(26, 28, 44));
    if (span > 0) {
        int w = 200 * (Q.xp - Q.level_xp) / span;
        if (w > 4) gradRR(&tft, 60, 178, w, 8, 4, RGB(255, 222, 120), RGB(230, 150, 30));
    }
}

// Copy That Beat, listening: the grid is hidden, the music dances.
static void drawListen(bool full)
{
    if (full) {
        tft.fillRect(0, TOP, W, STRIP_Y - TOP, C_BG);
        tft.setFont(&F::FreeSansBold12pt7b);
        tft.setTextDatum(middle_center);
        tft.setTextColor(C_TEXT_HI);
        tft.drawString("LISTEN...", W / 2, TOP + 26);
        tft.setFont(&F::Font2);
        tft.setTextColor(C_DIM);
        tft.drawString("remember where the hits land", W / 2, TOP + 50);
    }
    for (int b = 0; b < GV_BANDS; b++) {
        int x = 24 + b * 17, h = bands[b] * 90 / 255, y0 = TOP + 160;
        uint16_t c = mix565(RGB(70, 150, 255), RGB(255, 90, 170), b * 2);
        tft.fillRect(x, y0 - 92, 13, 92 - h, C_BG);
        if (h > 0) gradRR(&tft, x, y0 - h, 13, h, 3, lighten(c, 35), mix565(c, 0, 10));
    }
    for (int s = 0; s < GV_STEPS; s++)
        tft.fillCircle(30 + s * 17, TOP + 174, 3, s == curStep ? C_YEL : (s % 4 == 0 ? C_LINE : C_PANEL2));
}

// A ring around what the lesson wants you to touch.
static Rect hlRect()
{
    switch (Q.highlight) {
        case HL_PLAY: return {1, 1, 42, 24};
        case HL_GRID: return {CELL_X - 2, GRID_Y - 1, 16 * CELL_P + 2, 8 * ROW_H + 1};
        case HL_LABELS: return {0, GRID_Y - 1, LAB_W + 1, 8 * ROW_H + 1};
        case HL_PATTERNS: return picker ? Rect{PK_X - 4, PK_Y - 4, 4 * PK_W + 3 * PK_GX + 8, 2 * PK_H + PK_GY + 8} : Rect{PAT_X, 1, PAT_W, 24};
        case HL_TAB_BEAT: case HL_TAB_NOTE: case HL_TAB_FX: case HL_TAB_MIX: return {TAB_X + (Q.highlight - HL_TAB_BEAT) * TAB_W, 1, TAB_W, 24};
        case HL_FX_PAD: return {PAD_X - 1, PAD_Y - 1, PAD_W + 2, PAD_H + 2};
        case HL_DICE: return {FXB[3].x - 2, FXB[3].y - 2, FXB[3].w + 4, FXB[3].h + 4};
        default: return {0, 0, 0, 0};
    }
}

static void drawHighlight()
{
    if (Q.mode != QM_LESSON || Q.phase != QP_TASK || Q.highlight == HL_NONE) return;
    if (Q.highlight == HL_FX_PAD && view != V_FX) return;
    if (picker && Q.highlight != HL_PATTERNS) return;
    if ((Q.highlight == HL_GRID || Q.highlight == HL_LABELS) && view != V_BEAT && view != V_NOTE) return;
    Rect r = hlRect();
    int ph = (millis() / 9) % 64, k = ph < 32 ? ph : 63 - ph;
    uint16_t c = mix565(C_YEL, 0xFFFF, k / 2);
    tft.drawRoundRect(r.x, r.y, r.w, r.h, 5, c);
    if (Q.highlight != HL_GRID) tft.drawRoundRect(r.x + 1, r.y + 1, r.w - 2, r.h - 2, 4, c);
}

// ---------------------------------------------------------------- whole screen
static void enterView(View v)
{
    if (!viewOpen(v)) return;
    view = v;
    send1(GV_VIEW, (uint8_t)v);
    pad.deleteSprite();
    fader.deleteSprite();
    if (v == V_FX) { pad.setColorDepth(16); pad.createSprite(PAD_W, PAD_BAND); }
    if (v == V_MIX) { fader.setColorDepth(16); fader.createSprite(MIX_W - 2, FAD_H); }
    needFull = true;
}

static void drawAll()
{
    if (Q.mode != QM_DONE) fx8.deleteSprite();
    if (Q.mode != QM_HOME) beepSpr.deleteSprite();
    if (Q.mode == QM_HOME) { drawHome(); return; }
    if (Q.mode == QM_MAP) { drawMap(); return; }
    if (Q.mode == QM_DONE) { drawDoneStatic(); return; }
    tft.fillScreen(C_BG);
    drawTop();
    if (Q.mode == QM_CHALLENGE && Q.phase == QP_LISTEN) { picker = false; drawListen(true); drawStrip(); return; }
    if (picker) { drawPicker(); drawHighlight(); return; }
    switch (view) {
        case V_BEAT:
        case V_NOTE: drawGrid(); drawStrip(); break;
        case V_FX: drawPad(); drawFxButtons(); break;
        case V_MIX: for (int t = 0; t < GV_TRACKS; t++) drawStripMix(t); drawMeters(); break;
    }
    drawHighlight();
}

static void waiting()
{
    tft.fillScreen(C_BG);
    for (int r = 90; r > 0; r -= 2) tft.fillCircle(W / 2, 104, r, mix565(C_BG, RGB(70, 50, 160), (90 - r) / 12));
    tft.setTextDatum(middle_center);
    tft.setFont(&F::FreeSansBold12pt7b);
    tft.setTextColor(RGB(60, 40, 120));
    tft.drawString("microDeck Groove", W / 2 + 1, 102);
    tft.setTextColor(RGB(200, 184, 255));
    tft.drawString("microDeck Groove", W / 2, 100);
    tft.setFont(&F::Font2);
    tft.setTextColor(C_DIM);
    tft.drawString("waiting for Core 1...", W / 2, 132);
    for (int t = 0; t < GV_TRACKS; t++) glossy(&tft, 64 + t * 24, 160, 18, 18, 5, TC[t]);
}

// ---------------------------------------------------------------- touch handling
enum Drag { D_NONE, D_PAINT, D_TEMPO, D_PAD, D_FADER, D_BTN, D_DONE };
static Drag drag = D_NONE;
static int dragTrack, paintRow = -1, paintLast = -1, tempoX, tempoBpm, holdBtn = -1;
static bool paintOn, longDone;
static uint32_t downAt;
static int downX, downY;

static void setCellLocal(int row, int s, bool on)
{
    int t = view == V_BEAT ? row : selTrack();
    gv_step_t &st = M.pat[M.g.pattern][t][s];
    if (view == V_BEAT) {
        if (((st.f & ST_ON) != 0) == on) return;
        uint8_t m[2] = {(uint8_t)t, (uint8_t)s};
        send(GV_TOGGLE, m, 2);
        st.f = on ? ST_ON : (uint8_t)(st.f & ~ST_ON);   // shown at once (as the Cardputer does it); its echo brings the note
    } else {
        int deg = noteBase[t] + (7 - row);
        bool here = (st.f & ST_ON) && st.n == deg;
        if (here == on) return;
        uint8_t m[3] = {(uint8_t)t, (uint8_t)s, (uint8_t)deg};
        send(GV_TOGGLE, m, 3);
        if (on) { st.f |= ST_ON; st.n = deg; }
        else st.f &= ~ST_ON;
    }
    dirtyCell[t][s] = true;
    if (view == V_NOTE) for (int k = 0; k < GV_TRACKS; k++) dirtyCell[k][s] = true;
}

static bool cellAt(int x, int y, int *row, int *s)
{
    if (x < CELL_X || y < GRID_Y || y >= GRID_Y + 8 * ROW_H) return false;
    *s = (x - CELL_X) / CELL_P;
    *row = (y - GRID_Y) / ROW_H;
    return *s >= 0 && *s < GV_STEPS;
}

static void sendXY(int x, int y, bool down)
{
    int px = constrain((x - PAD_X) * 127 / PAD_W, 0, 127);
    int py = constrain((PAD_H - (y - PAD_Y)) * 127 / PAD_H, 0, 127);
    uint8_t m[3] = {(uint8_t)px, (uint8_t)py, (uint8_t)down};
    send(GV_XY, m, 3);
}

static void onDown(int x, int y)
{
    downAt = millis();
    downX = x;
    downY = y;
    longDone = false;
    drag = D_DONE;
    // ---- Beat Quest screens
    if (Q.mode == QM_HOME) {
        static const uint8_t modes[3] = {QM_MAP, QM_CHALLENGE, QM_STUDIO};
        for (int i = 0; i < 3; i++) {
            const Rect &r = HOME_BTN[i];
            if (x >= r.x && x < r.x + r.w && y >= r.y && y < r.y + r.h) send1(GV_Q_GO, modes[i]);
        }
        return;
    }
    if (Q.mode == QM_MAP) {
        if (y < 24 && x > 260) { send1(GV_Q_GO, QM_HOME); return; }
        for (int i = 0; i < GV_LESSONS; i++) {
            int dx = x - nodeX(i), dy = y - nodeY(i);
            if (dx * dx + dy * dy > 22 * 22) continue;
            if (i < Q.unlocked) send1(GV_Q_START, (uint8_t)i);
            else { snprintf(toastText, sizeof toastText, "Finish the lessons before"); toastUntil = millis() + 1200; }
            return;
        }
        return;
    }
    if (Q.mode == QM_DONE) {
        if (y >= 196) {
            if (x < 130) send1(GV_Q_GO, Q.phase == QP_BUILD ? QM_HOME : QM_MAP);
            else send(GV_Q_NEXT, nullptr, 0);
        }
        return;
    }
    if (bannerMode() && y >= STRIP_Y) {
        if (Q.mode == QM_CHALLENGE && Q.phase == QP_BUILD) {
            if (x >= 152 && x < 204) send(GV_Q_LISTEN, nullptr, 0);
            else if (x >= 206 && x < 252) send(GV_Q_HINT, nullptr, 0);
            else if (x >= 254) send(GV_Q_CHECK, nullptr, 0);
        } else if (Q.mode == QM_LESSON && x >= 258) send(Q.phase == QP_TALK ? GV_Q_NEXT : GV_Q_HINT, nullptr, 0);
        return;
    }
    if (Q.mode == QM_CHALLENGE && Q.phase == QP_LISTEN) return;   // listen: nothing to touch
    if (picker) {   // a key switches; anywhere else closes it (the play key still plays)
        int i = y >= TOP ? pickerAt(x, y) : -1;
        if (i >= 0) send1(GV_SELPAT, (uint8_t)i);
        if (y < TOP && x < 44) send1(GV_TRANSPORT, 0);
        openPicker(false);
        return;
    }
    if (y < TOP + 4) {   // (the bar's keys reach a little below it)
        if (x < 44) send1(GV_TRANSPORT, 0);
        else if (x < PAT_X) { drag = D_TEMPO; tempoX = x; tempoBpm = M.g.bpm; }
        else if (x < TAB_X) openPicker(true);
        else { enterView((View)constrain((x - TAB_X) / TAB_W, 0, 3)); }
        return;
    }
    switch (view) {
        case V_BEAT:
        case V_NOTE: {
            if (view == V_NOTE && !gv_is_melodic(selTrack())) {
                if (y > GRID_Y + 120 && y < GRID_Y + 154)
                    for (int i = 0; i < 3; i++)
                        if (x >= CELL_X + 20 + i * 86 && x < CELL_X + 96 + i * 86) send1(GV_SELECT, TR_BASS + i);
                return;
            }
            if (x < LAB_W && y < GRID_Y + 8 * ROW_H) {
                int r = (y - GRID_Y) / ROW_H;
                if (view == V_BEAT) { if (!trackOpen(r)) return; drag = D_BTN; dragTrack = r; }   // tap selects, hold mutes
                else {
                    int t = selTrack();
                    noteBase[t] += r < 4 ? 2 : -2;
                    noteBase[t] = constrain(noteBase[t], -7, 21);
                    needGrid = true;
                }
                return;
            }
            int r, s;
            if (cellAt(x, y, &r, &s)) {
                int t = view == V_BEAT ? r : selTrack();
                if (!trackOpen(t)) return;
                const gv_step_t &st = stepAt(t, s);
                bool on = view == V_BEAT ? (st.f & ST_ON) : ((st.f & ST_ON) && st.n == noteBase[t] + (7 - r));
                paintOn = !on;
                paintRow = r;
                paintLast = s;
                drag = D_PAINT;
                setCellLocal(r, s, paintOn);
            }
            break;
        }
        case V_FX:
            if (x >= PAD_X && x < PAD_X + PAD_W) { drag = D_PAD; padDown = true; trailN = 0; }
            else
                for (int i = 0; i < 4; i++) {
                    const Btn &b = FXB[i];
                    if (x < b.x || x >= b.x + b.w || y < b.y || y >= b.y + b.h) continue;
                    if (i < 2) { uint8_t m[2] = {FX_STUTTER, (uint8_t)(i + 1)}; send(GV_FX, m, 2); stutterOn = true; holdBtn = i; drag = D_BTN; }
                    else if (i == 2) { crushOn = !crushOn; uint8_t m[2] = {FX_CRUSH, crushOn}; send(GV_FX, m, 2); }
                    else send1(GV_DICE, 0xFF);
                    drawFxButtons();
                }
            break;
        case V_MIX: {
            int t = constrain(x / MIX_W, 0, 7);
            if (y >= MIX_BY - 2) {
                if (y < MIX_BY + MIX_BH + 1) send1(GV_MUTE, t);
                else send1(GV_SOLO, t);
            } else if (y < FAD_Y) send1(GV_SELECT, t);
            else { drag = D_FADER; dragTrack = t; }
            break;
        }
    }
}

static void onMove(int x, int y)
{
    switch (drag) {
        case D_PAINT: {
            int r, s;
            if (!cellAt(x, y, &r, &s)) break;
            if (view == V_BEAT ? (r != paintRow) : false) {   // painting follows the first row in BEAT
                r = paintRow;
            }
            if (s != paintLast || r != paintRow) {
                if (view == V_NOTE) paintRow = r;
                setCellLocal(r, s, paintOn);
                paintLast = s;
                longDone = true;   // a drag is not a hold
            }
            break;
        }
        case D_TEMPO: {
            int b = constrain(tempoBpm + (x - tempoX) / 3, 60, 200);
            if (b != M.g.bpm) { M.g.bpm = b; send1(GV_TEMPO, b); needTop = true; }
            break;
        }
        case D_PAD:
            if (trailN == 14) { memmove(trailX, trailX + 1, 13 * sizeof(int)); memmove(trailY, trailY + 1, 13 * sizeof(int)); trailN = 13; }
            trailX[trailN] = constrain(x - PAD_X, 0, PAD_W - 1);
            trailY[trailN] = constrain(y - PAD_Y, 0, PAD_H - 1);
            trailN++;
            if (millis() - padLast > 25) { padLast = millis(); sendXY(x, y, true); }
            break;
        case D_FADER: {
            int v = constrain((FAD_Y + FAD_H - 8 - y) * 127 / (FAD_H - 16), 0, 127);
            if (v != M.prm[dragTrack][P_7_LEVEL]) {
                M.prm[dragTrack][P_7_LEVEL] = v;
                uint8_t m[3] = {(uint8_t)dragTrack, P_7_LEVEL, (uint8_t)v};
                send(GV_SETPARAM, m, 3);
                drawStripMix(dragTrack);
            }
            break;
        }
        default: break;
    }
}

static void onHold()   // still down after 450 ms without moving
{
    if (drag == D_PAINT && view == V_BEAT) {
        int r, s;
        if (cellAt(downX, downY, &r, &s)) {
            // undo the tap's toggle, then step through accent / rolls
            const gv_step_t &st = stepAt(r, s);
            gv_step_t n = st;
            n.f |= ST_ON;   // if the tap had switched it off, it comes back on
            int k = gv_ratchet(n.f);
            if (!(n.f & ST_ACCENT) && k == 1) n.f |= ST_ACCENT;
            else if (k < 4) n.f = (uint8_t)((n.f & ~ST_RATCHET) | (k << 2));
            else n.f &= ~(ST_ACCENT | ST_RATCHET);
            uint8_t m[4] = {(uint8_t)r, (uint8_t)s, n.f, n.n};
            send(GV_SETSTEP, m, 4);
            M.pat[M.g.pattern][r][s] = n;
            dirtyCell[r][s] = true;
        }
    } else if (drag == D_BTN && view == V_BEAT) {
        send1(GV_MUTE, dragTrack);
    }
}

static void onUp(int x, int y)
{
    if (drag == D_BTN && view == V_BEAT && !longDone) send1(GV_SELECT, dragTrack);
    if (drag == D_BTN && view == V_FX && holdBtn >= 0) {
        uint8_t m[2] = {FX_STUTTER, 0};
        send(GV_FX, m, 2);
        stutterOn = false;
        holdBtn = -1;
        drawFxButtons();
    }
    if (drag == D_PAD) { padDown = false; sendXY(x, y, false); }
    drag = D_NONE;
}

static void pollTouch()
{
    static bool down = false;
    static int lx, ly;
    if (!calOk) return;
    int x, y;
    bool d = touchXY(&x, &y);
    if (d && !down) onDown(x, y);
    else if (d) {
        onMove(x, y);
        if (!longDone && millis() - downAt > 450 && abs(x - downX) < 10 && abs(y - downY) < 10) {
            longDone = true;
            onHold();
        }
    } else if (down) onUp(lx, ly);
    if (d) { lx = x; ly = y; }
    down = d;
}

// ---------------------------------------------------------------- main
void setup()
{
    setCpuFrequencyMhz(240);
#ifdef CYD_S3
    s3link.begin(Serial, cyds3::LINK_BAUD, 8192);
    USBSerial.setTxTimeoutMs(0);   // nobody listening: don't wait
    USBSerial.begin(115200);
    prefs.begin("groove", false);
    cyds3::begin(tft, 160);   // the maker's panel set-up, this panel's VCOM, the right way up
#else
    Serial.setRxBufferSize(8192);
    Serial.begin(GV_BAUD);
    pinMode(0, INPUT_PULLUP);
    pinMode(T_CLK, OUTPUT);
    pinMode(T_MOSI, OUTPUT);
    pinMode(T_CS, OUTPUT);
    pinMode(T_MISO, INPUT);
    pinMode(T_IRQ, INPUT);
    digitalWrite(T_CS, HIGH);
    prefs.begin("groove", false);
    tft.init();
    tft.setRotation(3);
    tft.setBrightness(150);
    calOk = prefs.getBytes("cal", cal, sizeof cal) == sizeof cal;
    if (!calOk || digitalRead(0) == LOW) calibrate();   // hold BOOT at power-on to calibrate again
#endif
    cell.setColorDepth(16);
    cell.createSprite(CELL_P - 2, ROW_H - 2);
    strip.setColorDepth(16);
    strip.createSprite(W, H - STRIP_Y);
    for (int t = 0; t < GV_TRACKS; t++) flashStep[t] = -1;
    waiting();
}

// the screen, read back and sent to the PC (test harness only)
static void sendShot()
{
    static uint16_t line[W];
    for (int y = 0; y < H; y++) {   // a row at a time, each marked, so a lost byte spoils one row only
        tft.readRect(0, y, W, 1, line);
        uint8_t hd[4] = {'R', 'W', (uint8_t)y, (uint8_t)(y >> 8)};
        Serial.write(hd, 4);
        Serial.write((const uint8_t *)line, sizeof line);
        Serial.flush();
        delayMicroseconds(1500);
    }
}

#ifdef CYD_S3
// The PC's test commands over the board's USB (the link is UART0): S a screenshot (the panel read back),
// D a demo song (no Cardputer needed), V<n> a view, T<x lo, x hi, y lo, y hi> a tap.
static void usbPoll()
{
    while (USBSerial.available()) {
        int c = USBSerial.read();
        if (c == 'S') {
            static uint16_t line[W];
            USBSerial.setTxTimeoutMs(200);
            USBSerial.write((const uint8_t *)"SHOT\n", 5);
            for (int y = 0; y < H; y++) { tft.readRect(0, y, W, 1, line); USBSerial.write((const uint8_t *)line, sizeof line); }
            USBSerial.flush();
            USBSerial.setTxTimeoutMs(0);
        } else if (c == 'D') {
            memset(&M, 0, sizeof M);
            M.g.bpm = 112, M.g.sel = 0, M.g.pattern = 0, M.g.next = 2;
            for (int t = 0; t < GV_TRACKS; t++) M.prm[t][P_7_LEVEL] = 60 + t * 8;
            for (int p = 0; p < 3; p++)
                for (int st = 0; st < GV_STEPS; st++) {
                    if (st % 4 == 0) M.pat[p][0][st].f = ST_ON;
                    if (st % 8 == 4) M.pat[p][1][st].f = ST_ON;
                    if (st % 2 == p % 2) M.pat[p][2][st].f = ST_ON;
                    if (p == 1 && st % 3 == 0) { M.pat[p][4][st].f = ST_ON; M.pat[p][4][st].n = st % 7; }
                }
            M.g.mute = 0x20, M.g.solo = 0x00;
            Q.mode = QM_STUDIO, Q.views = 0xFF, Q.tracks = 0xFF;
            haveSong = true, needFull = true;
        } else if (c == 'V') {
            uint32_t t0 = millis();
            while (!USBSerial.available() && millis() - t0 < 200) {}
            int v = USBSerial.read() - '0';
            if (v >= 0 && v < 4) { picker = false; enterView((View)v); }
        } else if (c == 'T') {
            uint8_t b[4];
            uint32_t t0 = millis();
            int n = 0;
            while (n < 4 && millis() - t0 < 200) if (USBSerial.available()) b[n++] = USBSerial.read();
            if (n == 4) { int x = b[0] | b[1] << 8, y = b[2] | b[3] << 8; onDown(x, y); onUp(x, y); }
        }
    }
}
#endif

void loop()
{
    static uint32_t lastReq = 0, lastAnim = 0, lastMeter = 0;
    pollLink();
    if (shotPending) { shotPending = false; sendShot(); }
    if (pendingView >= 0) { int v = pendingView; pendingView = -1; enterView((View)v); }
    if (tapX >= 0) { int x = tapX, y = tapY; tapX = tapY = -1; onDown(x, y); onUp(x, y); }
#ifdef CYD_S3
    usbPoll();
#endif
    if (!haveSong) {
#ifdef CYD_S3
        s3link.try_other(Serial, cyds3::LINK_BAUD);   // nothing heard yet: maybe the wires are the other way round
#endif
        if (millis() - lastReq > 500) { lastReq = millis(); send(GV_REQ_SYNC, nullptr, 0); }
        return;
    }
    pollTouch();
    pollLink();
    if (needFull) {
        needFull = needTop = needGrid = needLabels = needBanner = false;
        drawAll();
        return;
    }
    uint32_t t0 = millis();
    if (Q.mode == QM_HOME) {
        needTop = needGrid = needLabels = needBanner = false;
        if (t0 - lastAnim >= 40) { lastAnim = t0; animBeep(14, 74, 2, 0); }
        return;
    }
    if (Q.mode == QM_MAP) {
        needTop = needGrid = needLabels = needBanner = false;
        if (t0 - lastAnim >= 60) { lastAnim = t0; drawNode(Q.lesson, true); }
        return;
    }
    if (Q.mode == QM_DONE) {
        needTop = needGrid = needLabels = needBanner = false;
        if (t0 - lastAnim >= 33 && t0 - doneAt < 4000) { lastAnim = t0; animDone(); }
        return;
    }
    if (Q.mode == QM_CHALLENGE && Q.phase == QP_LISTEN) {
        needGrid = needLabels = false;
        if (needTop) { needTop = false; drawTop(); }
        if (t0 - lastMeter >= 33) { lastMeter = t0; drawListen(false); drawStrip(); }
        return;
    }
    if (picker) {   // the picker covers the views: only the bar (and the picker, when patterns change) update
        if (needTop) { needTop = false; drawTop(); }
        if (needGrid) { needGrid = false; drawPicker(); }
        needLabels = needBanner = false;
        static uint32_t lastHl = 0;
        if (t0 - lastHl >= 50) { lastHl = t0; drawHighlight(); }
        return;
    }
    if (needBanner) { needBanner = false; drawStrip(); }
    if (needTop) { needTop = false; drawTop(); }
    if (needGrid) {
        needGrid = false;
        if (view == V_BEAT || view == V_NOTE) drawGrid();
        else if (view == V_MIX) needFull = true;
    }
    if (needLabels) { needLabels = false; if (view == V_BEAT || view == V_NOTE) drawLabels(); }
    uint32_t now = millis();
    if (now - lastAnim >= 16) {
        lastAnim = now;
        if (view == V_BEAT || view == V_NOTE) updateCells();
        if (view == V_FX && (padDown || trailN)) {
            if (!padDown && trailN) trailN--;   // the trail fades after the lift
            drawPad();
        }
        static uint32_t lastHl = 0;
        if (now - lastHl >= 50) { lastHl = now; drawHighlight(); }
    }
    if (now - lastMeter >= 33) {
        lastMeter = now;
        if (view == V_BEAT || view == V_NOTE) drawStrip();
        if (view == V_MIX) drawMeters();
    }
}
