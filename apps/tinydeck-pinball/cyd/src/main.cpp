// TinyDeck Pinball, the top screen (CYD-S3): the upper playfield of "Nebula".
//
// The Cardputer runs the table and tells this screen where the balls are (500 times a second), how
// bright each lamp is, and what the score display says. Core 0 listens; core 1 redraws only what changed
// (as Rollaway does): each changed rectangle is composed into one of two internal buffers while the other
// goes to the panel by DMA. The table's art comes from flash (painted on the PC: tools/art.py), each lamp
// blends between its off and lit art, the balls are shaded steel moved on from where they were last told
// to the moment they're drawn, and the score display is an amber dot matrix along the top.
//
// Fingers: the left half holds the left flipper, the right half the right one (both at once with two
// fingers); with a ball on the plunger, a finger draws it back and letting go fires; a tap starts a game.
#include "tdk_return_cyd.h"
#include <Arduino.h>
#include <Preferences.h>   // (for the board file: PlatformIO finds libraries from here)
#include "cyd_s3_board.h"
#include "esp_heap_caps.h"
#include "pinball.h"
#include "pbdraw.h"
#include "art_top.h"

class LGFX : public cyds3::Device {
public:
    LGFX() : cyds3::Device(80000000) {}
};
static LGFX tft;
static cyds3::Link s3link;

constexpr int W = 320, H = 240;
constexpr float K = PB_TOP_PX;
constexpr float BALLR = PB_BALL_R * PB_TOP_PX;
constexpr int DMD_PX = 28;               // the score display's height in pixels
constexpr int DW = 160, DH = 14;         // its dots

// ---------------------------------------------------------------- what the Cardputer said (core 0 writes)
static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static pb_balls_t s_balls;
static uint32_t s_balls_at;   // micros() when they came
static pb_lamps_t s_lamps;
static pb_dmd_t s_dmd;
static volatile bool s_linked;
static volatile uint32_t s_heard;
struct Pop { float x, y; int32_t value; uint8_t color; float age; bool on; };
static Pop s_pops_in[8];
static volatile int s_pin_w, s_pin_r;

static void send(uint8_t type, const void *p, int n)
{
    uint8_t buf[40];
    int len = pb_frame(buf, type, p, n);
    Serial.write(buf, len);
}

static void linkTask(void *)
{
    static pb_parser_t ps = {};
    uint32_t lastReq = 0;
    for (;;) {
        int n = 0;
        while (Serial.available()) {
            uint8_t type;
            const uint8_t *p;
            int len;
            n++;
            uint8_t c = (uint8_t)Serial.read();
            tdk_home_feed(c);
            if (!pb_feed(&ps, c, &type, &p, &len)) continue;
            s3link.heard();
            s_heard = millis();
            s_linked = true;
            portENTER_CRITICAL(&s_mux);
            if (type == PB_BALLS && len >= (int)sizeof(pb_balls_t)) { memcpy(&s_balls, p, sizeof s_balls); s_balls_at = micros(); }
            else if (type == PB_LAMPS && len >= (int)sizeof(pb_lamps_t)) memcpy(&s_lamps, p, sizeof s_lamps);
            else if (type == PB_DMD && len >= (int)sizeof(pb_dmd_t)) memcpy(&s_dmd, p, sizeof s_dmd);
            else if (type == PB_POP && len >= (int)sizeof(pb_pop_t)) {
                pb_pop_t pp;
                memcpy(&pp, p, sizeof pp);
                Pop &o = s_pops_in[s_pin_w & 7];
                o.x = pp.x; o.y = pp.y; o.value = pp.value; o.color = pp.color; o.age = 0; o.on = true;
                s_pin_w = s_pin_w + 1;
            }
            portEXIT_CRITICAL(&s_mux);
        }
        if (s_linked && millis() - s_heard > 3000) s_linked = false;
        if (!s_linked) {
            s3link.try_other(Serial, cyds3::LINK_BAUD);   // nothing heard yet: maybe the wires are the other way round
            if (millis() - lastReq > 500) { lastReq = millis(); send(PB_REQ, nullptr, 0); }
        }
        if (!n) vTaskDelay(1);
    }
}

// ---------------------------------------------------------------- the score display: amber dots
static uint8_t s_dots[DH][DW];          // 0..255
static LGFX_Sprite s_dmdspr;
static bool s_dmd_dirty = true;

static void fmt_num(char *b, int n, uint32_t v)
{
    char t[16];
    snprintf(t, sizeof t, "%u", (unsigned)v);
    int l = (int)strlen(t), k = 0;
    for (int i = 0; i < l && k < n - 1; i++) {
        b[k++] = t[i];
        if ((l - i - 1) % 3 == 0 && i < l - 1 && k < n - 1) b[k++] = ',';
    }
    b[k] = 0;
}

// renders the display's dots for this moment; returns true if they changed
static bool dmd_render(const pb_dmd_t &d, uint32_t now, bool attract)
{
    static uint8_t last_frame = 255;
    static uint32_t frame_at;
    if (d.frame != last_frame) { last_frame = d.frame; frame_at = now; }
    uint32_t age = now - frame_at;
    LGFX_Sprite &s = s_dmdspr;
    s.fillScreen(0);
    s.setTextColor(255);
    char b[40];
    bool blink_off = d.mode == DMD_BLINK && (now / 130) % 4 == 3;
    if (d.mode == DMD_SCORE) {
        fmt_num(b, sizeof b, d.score);
        s.setFont(&fonts::DejaVu12);
        s.setTextDatum(middle_right);
        s.drawString(b, DW - 3, DH / 2 + 1);
        s.setFont(&fonts::Font0);
        s.setTextDatum(middle_left);
        snprintf(b, sizeof b, "BALL %d", d.ball);
        s.drawString(b, 2, DH / 2);
    } else if (!blink_off) {
        if (d.sub[0]) {
            s.setFont(&fonts::Font0);
            s.setTextDatum(top_center);
            s.drawString(d.text, DW / 2, 0);
            s.drawString(d.sub, DW / 2, 7);
        } else {
            s.setFont(&fonts::DejaVu12);
            s.setTextDatum(middle_center);
            s.drawString(d.text, DW / 2, DH / 2 + 1);
        }
    }
    // effects: a wipe in when the text changes; a light sweeping across the big title
    int wipe = d.mode == DMD_SCORE ? DW : (int)(age * DW / 140);
    float sweep = d.mode == DMD_BIG ? fmodf(now / 9.0f, DW * 2.0f) - DW / 2 : -1000;
    uint8_t *px = (uint8_t *)s.getBuffer();
    bool changed = false;
    for (int y = 0; y < DH; y++)
        for (int x = 0; x < DW; x++) {
            int v = px[y * DW + x] ? 255 : 0;
            if (x > wipe) v = 0;
            if (v && sweep > -999) { float dx = fabsf(x - y * 0.6f - sweep); v = dx < 10 ? 255 : 150; }
            if (x == wipe && wipe < DW) v = 200;
            if (s_dots[y][x] != v) { s_dots[y][x] = (uint8_t)v; changed = true; }
        }
    (void)attract;
    return changed;
}

// one pixel of the display: round amber dots on black
static inline uint16_t dmd_pixel(int x, int y)
{
    int dx = x >> 1, dy = y >> 1;
    if (dy >= DH) return 0x0841;
    int v = s_dots[dy][dx];
    int sub = (x & 1) + (y & 1) * 2;
    static const uint8_t W4[4] = {255, 150, 150, 70};
    int k = W4[sub];
    if (!v) return sub == 0 ? pb_rgb(34, 14, 4) : sub == 3 ? 0 : pb_rgb(18, 7, 2);
    int r = 255 * k / 255, g = (v > 200 ? 130 : 90) * k / 255, bb = 24 * k / 255;
    return pb_rgb(r * v / 255, g * v / 255, bb * v / 255);
}

// ---------------------------------------------------------------- score popups
struct LivePop { float x, y; char text[12]; uint16_t color; float t; bool on; int w; };
static LivePop s_pops[6];
static LGFX_Sprite s_popspr;
static uint8_t s_popmask[6][10 * 64];

// ---------------------------------------------------------------- composing
struct Rect { int x0, y0, x1, y1; };
static Rect s_rects[40];
static int s_nr;
static void add_rect(int x0, int y0, int x1, int y1)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > W) x1 = W;
    if (y1 > H) y1 = H;
    if (x1 <= x0 || y1 <= y0) return;
    Rect r = {x0, y0, x1, y1};
    for (bool again = true; again;) {
        again = false;
        for (int i = 0; i < s_nr; i++) {
            Rect &o = s_rects[i];
            if (r.x0 <= o.x1 + 3 && o.x0 <= r.x1 + 3 && r.y0 <= o.y1 + 3 && o.y0 <= r.y1 + 3) {
                r.x0 = min(r.x0, o.x0); r.y0 = min(r.y0, o.y0); r.x1 = max(r.x1, o.x1); r.y1 = max(r.y1, o.y1);
                s_rects[i] = s_rects[--s_nr];
                again = true;
                break;
            }
        }
    }
    if (s_nr < 40) s_rects[s_nr++] = r;
    else { s_rects[0] = {0, 0, W, H}; s_nr = 1; }
}

struct DrawBall { float x, y; float a; };   // screen pixels, alpha (trails are faint)
static DrawBall s_db[PB_MAXBALLS * 3], s_db_old[PB_MAXBALLS * 3];
static int s_ndb, s_ndb_old;
static uint8_t s_lvl[LAMP_COUNT], s_lvl_old[LAMP_COUNT];
static uint8_t s_gi = 15, s_gi_old = 255;
static float s_spin, s_spin_old = -1;
static float s_plunge, s_plunge_old = -1;

static inline void ball_rect(const DrawBall &b, int *x0, int *y0, int *x1, int *y1)
{
    *x0 = (int)(b.x - BALLR) - 2; *y0 = (int)(b.y - BALLR) - 2;
    *x1 = (int)(b.x + BALLR * 1.5f) + 4; *y1 = (int)(b.y + BALLR * 1.7f) + 4;
}

static const int SPIN_X0 = (int)(18 * K), SPIN_X1 = (int)(62 * K) + 1, SPIN_Y = (int)(PB_SPINNER_Y * K);
static const int PL_X0 = (int)(563 * K), PL_X1 = (int)(593 * K) + 1;

static void compose(int x0, int y0, int w, int h, uint16_t *out)
{
    int lk[LAMP_COUNT];
    for (int i = 0; i < LAMP_COUNT; i++) lk[i] = s_lvl[i] * 32 / 15;
    int gk = 6 + s_gi * 26 / 15;
    for (int y = 0; y < h; y++) {
        int yy = y0 + y;
        uint16_t *o = out + y * w;
        if (yy < DMD_PX) {
            for (int x = 0; x < w; x++) o[x] = dmd_pixel(x0 + x, yy);
            continue;
        }
        const uint16_t *bg = TOP_BG + yy * W + x0, *li = TOP_LIT + yy * W + x0;
        const uint8_t *mp = TOP_MAP + yy * W + x0;
        for (int x = 0; x < w; x++) {
            uint16_t c = bg[x];
            int m = mp[x];
            if (m && lk[m]) c = pb_mix(c, li[x], lk[m]);
            if (gk < 32) c = pb_scale(c, gk);
            o[x] = c;
        }
    }
    // the spinner: a steel plate turning on its wire
    if (y0 <= SPIN_Y + 6 && y0 + h > SPIN_Y - 6 && x0 < SPIN_X1 && x0 + w > SPIN_X0) {
        float c = cosf(s_spin * 6.2831853f);
        float hh = fabsf(c) * 4.2f + 0.6f;
        int bright = 120 + (int)(c * 110);
        for (int y = SPIN_Y - 6; y <= SPIN_Y + 6; y++) {
            if (y < y0 || y >= y0 + h) continue;
            float d = fabsf(y + 0.5f - SPIN_Y);
            if (d > hh + 0.5f) continue;
            float cov = hh + 0.5f - d;
            cov = cov > 1 ? 1 : cov;
            int shade = bright - (int)(d * 12 * (c > 0 ? 1 : -1));
            for (int x = SPIN_X0 + 2; x < SPIN_X1 - 2; x++) {
                if (x < x0 || x >= x0 + w) continue;
                uint16_t &p = out[(y - y0) * w + (x - x0)];
                p = pb_mix(p, pb_rgb(shade, shade + 6, shade + 20), (int)(cov * 32));
            }
        }
    }
    // the plunger: a red rubber tip on a steel rod
    {
        float tip = (PB_PLUNGER_Y + s_plunge * 16) * K;
        int ty = (int)tip;
        for (int y = ty; y < H; y++) {
            if (y < y0 || y >= y0 + h) continue;
            for (int x = PL_X0; x < PL_X1; x++) {
                if (x < x0 || x >= x0 + w) continue;
                uint16_t c;
                if (y < ty + 2) c = pb_rgb(200, 40, 50);                      // the tip
                else if (abs(x - (PL_X0 + PL_X1) / 2) <= 1) {                  // the rod
                    int k = 200 - abs(x - (PL_X0 + PL_X1) / 2) * 60;
                    c = pb_rgb(k, k, k + 15);
                } else continue;
                out[(y - y0) * w + (x - x0)] = c;
            }
        }
    }
    // the balls' shadows, then the balls
    for (int i = 0; i < s_ndb; i++) {
        const DrawBall &b = s_db[i];
        if (b.a < 0.99f) continue;
        float cx = b.x + 0.25f * BALLR, cy = b.y + 0.4f * BALLR;
        int ax = max((int)(cx - BALLR * 1.2f), x0), ay = max((int)(cy - BALLR * 1.2f), y0);
        int bx = min((int)(cx + BALLR * 1.2f) + 2, x0 + w), by = min((int)(cy + BALLR * 1.2f) + 2, y0 + h);
        for (int y = max(ay, DMD_PX); y < by; y++)
            for (int x = ax; x < bx; x++) {
                int k = pb_shadow(x + 0.5f - cx, y + 0.5f - cy, BALLR);
                if (k) { uint16_t &o = out[(y - y0) * w + (x - x0)]; o = pb_scale(o, 32 - k); }
            }
    }
    for (int i = s_ndb - 1; i >= 0; i--) {
        const DrawBall &b = s_db[i];
        int ax = max((int)(b.x - BALLR) - 1, x0), ay = max((int)(b.y - BALLR) - 1, max(y0, DMD_PX));
        int bx = min((int)(b.x + BALLR) + 2, x0 + w), by = min((int)(b.y + BALLR) + 2, y0 + h);
        for (int y = ay; y < by; y++)
            for (int x = ax; x < bx; x++) {
                uint16_t c;
                int k = pb_ball_pixel(x + 0.5f - b.x, y + 0.5f - b.y, BALLR, &c);
                if (k) { uint16_t &o = out[(y - y0) * w + (x - x0)]; o = pb_mix(o, c, (int)(k * b.a)); }
            }
    }
    // score popups
    for (int i = 0; i < 6; i++) {
        const LivePop &p = s_pops[i];
        if (!p.on) continue;
        int px0 = (int)p.x - p.w / 2, py0 = (int)p.y - 4;
        float fade = p.t < 0.6f ? 1 : 1 - (p.t - 0.6f) / 0.4f;
        for (int y = 0; y < 9; y++) {
            int yy = py0 + y;
            if (yy < y0 || yy >= y0 + h || yy < DMD_PX) continue;
            for (int x = 0; x < p.w; x++) {
                int xx = px0 + x;
                if (xx < x0 || xx >= x0 + w) continue;
                uint8_t m = s_popmask[i][y * 64 + x];
                if (!m) continue;
                uint16_t &o = out[(yy - y0) * w + (xx - x0)];
                o = m == 2 ? pb_scale(o, 32 - (int)(16 * fade)) : pb_mix(o, p.color, (int)(32 * fade));
            }
        }
    }
}

static uint16_t *s_buf[2];
constexpr int BUFPX = 320 * 40;
static int s_cur;
static uint32_t s_px_frame;
static void push_rect(const Rect &r)
{
    int w = r.x1 - r.x0;
    int rows = BUFPX / w;
    for (int y = r.y0; y < r.y1; y += rows) {
        int h = y + rows > r.y1 ? r.y1 - y : rows;
        uint16_t *b = s_buf[s_cur];
        compose(r.x0, y, w, h, b);
        for (int i = 0; i < w * h; i++) b[i] = (uint16_t)(b[i] >> 8 | b[i] << 8);
        tft.waitDMA();
        tft.pushImageDMA(r.x0, y, w, h, (lgfx::swap565_t *)b);
        s_cur ^= 1;
        s_px_frame += w * h;
    }
}

static void waiting_screen()
{
    // the table, dark, with a word on the display: until the Cardputer is heard
    s_gi = 5;
    memset(s_lvl, 0, sizeof s_lvl);
    pb_dmd_t d = {};
    d.mode = DMD_TWO;
    strcpy(d.text, "TINYDECK PINBALL");
    strcpy(d.sub, "WAITING FOR THE CARDPUTER");
    dmd_render(d, millis(), true);
    s_nr = 0;
    add_rect(0, 0, W, H);
    push_rect(s_rects[0]);
    tft.waitDMA();
}

// ---------------------------------------------------------------- fingers
static void poll_touch()
{
    static int was;
    static uint32_t last;
    cyds3::Touch t = cyds3::read_touch(tft);
    bool moved = t.n != was;
    if (!moved && !t.n) return;
    if (!moved && millis() - last < 20) return;
    pb_touch_t m = {};
    m.n = (uint8_t)t.n;
    for (int i = 0; i < t.n && i < 2; i++) m.x[i] = (int16_t)t.x[i], m.y[i] = (int16_t)t.y[i];
    send(PB_TOUCH, &m, sizeof m);
    was = t.n;
    last = millis();
}

void setup()
{
    setCpuFrequencyMhz(240);
    s3link.begin(Serial, cyds3::LINK_BAUD, 4096);
    cyds3::begin(tft, 190);
    for (auto &b : s_buf) b = (uint16_t *)heap_caps_malloc(BUFPX * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    s_dmdspr.setColorDepth(8);
    s_dmdspr.createSprite(DW, DH);
    s_popspr.setColorDepth(8);
    s_popspr.createSprite(64, 10);
    tft.startWrite();
    waiting_screen();
    xTaskCreatePinnedToCore(linkTask, "link", 4096, nullptr, 6, nullptr, 0);
}

static void make_pop(LivePop &p, const Pop &in)
{
    p.x = in.x * K; p.y = in.y * K;
    p.t = 0;
    p.on = true;
    static const uint16_t COL[4] = {0xFFFF, 0xFEA0, 0x5FFF, 0xFBDF};
    p.color = COL[in.color & 3];
    fmt_num(p.text, sizeof p.text, (uint32_t)in.value);
    s_popspr.fillScreen(0);
    s_popspr.setFont(&fonts::Font0);
    s_popspr.setTextDatum(top_left);
    s_popspr.setTextColor(255);
    s_popspr.drawString(p.text, 1, 1);
    int tw = s_popspr.textWidth(p.text) + 3;
    p.w = tw > 64 ? 64 : tw;
    int idx = (int)(&p - s_pops);
    uint8_t *px = (uint8_t *)s_popspr.getBuffer();
    memset(s_popmask[idx], 0, sizeof s_popmask[idx]);
    for (int y = 0; y < 10; y++)
        for (int x = 0; x < 64; x++)
            if (px[y * 64 + x]) {
                s_popmask[idx][y * 64 + x] = 1;
                for (int dy = 0; dy <= 1; dy++)   // a dark outline under the digits, so they read on anything
                    for (int dx = 0; dx <= 1; dx++) {
                        int yy = y + dy, xx = x + dx;
                        if (yy < 10 && xx < 64 && !px[yy * 64 + xx] && !s_popmask[idx][yy * 64 + xx]) s_popmask[idx][yy * 64 + xx] = 2;
                    }
            }
}

void loop()
{
    static uint32_t last = micros(), lastFps = millis(), frames = 0, busy_us = 0, rects = 0;
    uint32_t now_us = micros(), now = millis();
    float dt = (now_us - last) / 1e6f;
    last = now_us;
    if (!s_linked) {
        static uint32_t lastWait;
        if (now - lastWait > 1000) { lastWait = now; waiting_screen(); s_gi_old = 255; }
        delay(5);
        return;
    }
    poll_touch();
    uint32_t t0 = micros();
    // what to draw now
    pb_balls_t bs;
    pb_dmd_t dm;
    uint32_t at;
    portENTER_CRITICAL(&s_mux);
    bs = s_balls; at = s_balls_at;
    memcpy(s_lvl, s_lamps.level, sizeof s_lvl);
    s_gi = s_lamps.gi;
    dm = s_dmd;
    Pop fresh[8];
    int nfresh = 0;
    while (s_pin_r != s_pin_w && nfresh < 8) { fresh[nfresh++] = s_pops_in[s_pin_r & 7]; s_pin_r = s_pin_r + 1; }
    portEXIT_CRITICAL(&s_mux);
    s_nr = 0;
    for (int f = 0; f < nfresh; f++) {   // new score popups (the oldest makes room)
        int slot = 0;
        for (int i = 0; i < 6; i++) if (!s_pops[i].on) { slot = i; break; } else if (s_pops[i].t > s_pops[slot].t) slot = i;
        if (s_pops[slot].on) add_rect((int)s_pops[slot].x - 34, (int)s_pops[slot].y - 6, (int)s_pops[slot].x + 34, (int)s_pops[slot].y + 7);
        make_pop(s_pops[slot], fresh[f]);
    }
    float age = (now_us - at) / 1e6f;   // (told 500 times a second: a few ms at most, unless the link stalls)
    if (age > 0.03f) age = 0.03f;
    s_spin = bs.spinner / 65536.0f;
    s_plunge = bs.plunger / 1000.0f;
    // the balls, moved on to this moment, with faint trails when they fly
    s_ndb = 0;
    for (int i = 0; i < bs.n && i < PB_MAXBALLS; i++) {
        const pb_ball_t &b = bs.b[i];
        float x = b.x / 8.0f + b.vx * age, y = b.y / 8.0f + b.vy * age;
        float sp = sqrtf((float)b.vx * b.vx + (float)b.vy * b.vy);
        if (y * K > H + BALLR + 2) continue;
        if (sp > 1300) {
            for (int k = 2; k >= 1; k--) {
                float tt = k * 0.0055f;
                s_db[s_ndb++] = {(x - b.vx * tt) * K, (y - b.vy * tt) * K, k == 2 ? 0.18f : 0.38f};
            }
        }
        s_db[s_ndb++] = {x * K, y * K, 1.0f};
    }
    // what changed
    if (s_gi != s_gi_old) add_rect(0, 0, W, H);
    else {
        for (int i = 0; i < s_ndb_old; i++) { int a, b, c, d; ball_rect(s_db_old[i], &a, &b, &c, &d); add_rect(a, b, c, d); }
        for (int i = 0; i < s_ndb; i++) { int a, b, c, d; ball_rect(s_db[i], &a, &b, &c, &d); add_rect(a, b, c, d); }
        for (int l = 1; l < LAMP_COUNT; l++)
            if (s_lvl[l] != s_lvl_old[l] && TOP_LAMP_RECT[l][2]) add_rect(TOP_LAMP_RECT[l][0], TOP_LAMP_RECT[l][1], TOP_LAMP_RECT[l][2], TOP_LAMP_RECT[l][3]);
        if (s_spin != s_spin_old) add_rect(SPIN_X0, SPIN_Y - 7, SPIN_X1, SPIN_Y + 8);
        if (s_plunge != s_plunge_old) add_rect(PL_X0, (int)(PB_PLUNGER_Y * K) - 2, PL_X1, H);
    }
    if (dmd_render(dm, now, false)) add_rect(0, 0, W, DMD_PX);
    for (int i = 0; i < 6; i++) {
        LivePop &p = s_pops[i];
        if (!p.on) continue;
        add_rect((int)p.x - p.w / 2 - 2, (int)p.y - 6, (int)p.x + p.w / 2 + 2, (int)p.y + 7);
        p.t += dt;
        p.y -= dt * 22;
        if (p.t >= 1.0f) p.on = false;
        else add_rect((int)p.x - p.w / 2 - 2, (int)p.y - 6, (int)p.x + p.w / 2 + 2, (int)p.y + 7);
    }
    s_px_frame = 0;
    for (int i = 0; i < s_nr; i++) push_rect(s_rects[i]);
    rects += s_nr;
    memcpy(s_db_old, s_db, sizeof s_db);
    s_ndb_old = s_ndb;
    memcpy(s_lvl_old, s_lvl, sizeof s_lvl);
    s_gi_old = s_gi;
    s_spin_old = s_spin;
    s_plunge_old = s_plunge;
    if (s_nr) { frames++; busy_us += micros() - t0; }
    else delayMicroseconds(300);
    if (now - lastFps >= 2000) {
        uint8_t m[5];
        m[0] = (uint8_t)min(255u, frames * 1000 / (now - lastFps));
        uint16_t a = (uint16_t)(frames ? rects / frames : 0), b = (uint16_t)(frames ? busy_us / frames : 0);
        memcpy(m + 1, &a, 2); memcpy(m + 3, &b, 2);
        send(PB_FPS, m, sizeof m);
        lastFps = now; frames = 0; busy_us = 0; rects = 0;
    }
}
