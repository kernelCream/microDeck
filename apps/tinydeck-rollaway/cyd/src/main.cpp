// Rollaway, the top screen: it draws the table and the ball (from where the Cardputer says it is, moved on
// to the moment it's drawn) and sends the Cardputer the finger: hold the ball and throw it, swipe to
// flick it, tap to send it toward the tap. Only the pixels around the ball are drawn again, into one of
// two buffers while the other goes to the panel by DMA.
#include "tdk_return_cyd.h"
#include <Arduino.h>
#include <Preferences.h>   // (for the board file: PlatformIO finds libraries from here)
#include "cyd_s3_board.h"
#include "roll.h"
#include "esp_heap_caps.h"

class LGFX : public cyds3::Device {
public:
    LGFX() : cyds3::Device(80000000) {}
};
static LGFX tft;
static cyds3::Link s3link;

// ---------------------------------------------------------------- what the Cardputer says
static RwBallMsg M;
static uint32_t m_at;          // micros() when it came
static bool have_ball, have_table;
static RwGeo G = rw_geo(RW_DEF_GAP, RW_DEF_OFF);
static bool calib, redraw_all = true;
static uint32_t heard_at;

static void send(uint8_t type, const void *p, int n)
{
    uint8_t b[32];
    Serial.write(b, rw_frame(b, type, p, n));
}
static void poll_link()
{
    static rw_parser_t ps;
    while (Serial.available()) {
        uint8_t c = (uint8_t)Serial.read(), type;
        tdk_home_feed(c);
        const uint8_t *p;
        int len;
        if (!rw_feed(&ps, c, &type, &p, &len)) continue;
        s3link.heard();
        heard_at = millis();
        if (type == RW_BALL && len >= (int)sizeof(RwBallMsg)) { memcpy(&M, p, sizeof M); m_at = micros(); have_ball = true; }
        else if (type == RW_TABLE && len >= (int)sizeof(RwTableMsg)) {
            RwTableMsg t;
            memcpy(&t, p, sizeof t);
            if (!have_table || t.gap != G.gap || t.off != G.off || (bool)t.calib != calib) {
                G = rw_geo(t.gap, t.off);
                calib = t.calib;
                redraw_all = true;
            }
            have_table = true;
        }
    }
}

// ---------------------------------------------------------------- the finger
static void poll_touch()
{
    static bool down;
    static uint32_t last;
    cyds3::Touch t = cyds3::read_touch(tft);
    bool d = t.n > 0;
    if (d && (!down || millis() - last >= 12)) {
        uint8_t m[5] = {(uint8_t)(down ? 2 : 1), (uint8_t)t.x[0], (uint8_t)(t.x[0] >> 8), (uint8_t)t.y[0], (uint8_t)(t.y[0] >> 8)};
        send(RW_TOUCH, m, 5);
        last = millis();
    } else if (!d && down) {
        uint8_t m[5] = {0, 0, 0, 0, 0};
        send(RW_TOUCH, m, 5);
    }
    down = d;
}

// ---------------------------------------------------------------- drawing
static const int BUF_W = 200, BUF_H = 160;   // the most a frame ever needs (a fast ball's old and new place)
static uint16_t *buf[2];
static int cur;
static uint16_t *table;   // the table without the ball, panel order, in PSRAM (read by the CPU only: no DMA from it)

static void draw_rect(int x0, int y0, int x1, int y1, const RwView &v)
{
    int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return;
    if (w * h > BUF_W * BUF_H) {   // too big for one go: in strips of rows
        int rows = BUF_W * BUF_H / w;
        for (int y = y0; y < y1; y += rows) draw_rect(x0, y, x1, y + rows < y1 ? y + rows : y1, v);
        return;
    }
    uint16_t *b = buf[cur];
    rw_draw(b, w, x0, y0, x1, y1, 0, G, calib, v, table, RW_TOP_W, true);   // (while the other buffer is going out)
    tft.waitDMA();
    tft.pushImageDMA(x0, y0, w, h, (const lgfx::swap565_t *)b);
    cur ^= 1;
}

// the table, worked out once (and again when the fit changes)
static void make_table()
{
    if (table) rw_draw(table, RW_TOP_W, 0, 0, RW_TOP_W, RW_TOP_H, 0, G, calib, RwView{}, nullptr, 0, true);
}
static void waiting()
{
    tft.setTextDatum(lgfx::middle_center);
    tft.setFont(&lgfx::fonts::DejaVu18);
    tft.setTextColor(0xFFFF);
    tft.drawString("Rollaway", 160, 104);
    tft.setFont(&lgfx::fonts::DejaVu12);
    tft.setTextColor(0x9CF3);
    tft.drawString("waiting for Core 1...", 160, 132);
}

void setup()
{
    setCpuFrequencyMhz(240);
    s3link.begin(Serial, cyds3::LINK_BAUD, 2048);
    cyds3::begin(tft, 190);
    for (auto &b : buf) b = (uint16_t *)heap_caps_malloc(BUF_W * BUF_H * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    table = (uint16_t *)heap_caps_malloc(RW_TOP_W * RW_TOP_H * 2, MALLOC_CAP_SPIRAM);
    make_table();
    tft.startWrite();
    RwView none = {};
    draw_rect(0, 0, RW_TOP_W, RW_TOP_H, none);
    tft.waitDMA();
    waiting();
}

void loop()
{
    static int px0, py0, px1, py1;
    static bool had;
    static uint32_t last_req, frames, t_fps;
    poll_link();
    if (!have_table) {
        s3link.try_other(Serial, cyds3::LINK_BAUD);   // nothing heard yet: maybe the wires are the other way round
        if (millis() - last_req > 400) { last_req = millis(); send(RW_REQ, nullptr, 0); }
        delay(5);
        return;
    }
    poll_touch();
    // the ball, moved on from when it was told to now (its speed, and its roll)
    float dt = (micros() - m_at) / 1e6f;
    dt = dt > 0.06f ? 0.06f : dt;
    float q[4] = {M.q[0], M.q[1], M.q[2], M.q[3]};
    float x = M.x + M.vx * dt, y = M.y + M.vy * dt;
    rw_roll(q, M.vx, M.vy, dt);
    RwView v = have_ball ? rw_view(0, G, x, y, q, M.look) : RwView{};
    static RwView last;
    bool same = v.show == last.show && fabsf(v.x - last.x) < 0.05f && fabsf(v.y - last.y) < 0.05f && v.look == last.look &&
                fabsf(v.m[0] - last.m[0]) + fabsf(v.m[4] - last.m[4]) + fabsf(v.m[8] - last.m[8]) + fabsf(v.m[1] - last.m[1]) < 2e-4f;
    if (!redraw_all && same) { delay(2); return; }   // nothing moved
    last = v;
    if (redraw_all) {   // the table again (a new fit, the fitting pattern, the first frame)
        redraw_all = false;
        tft.waitDMA();
        make_table();
        draw_rect(0, 0, RW_TOP_W, RW_TOP_H, v);
        had = v.show;
        if (had) rw_bounds(v, RW_TOP_W, RW_TOP_H, &px0, &py0, &px1, &py1);
    } else if (v.show || had) {
        int x0, y0, x1, y1;
        if (v.show) rw_bounds(v, RW_TOP_W, RW_TOP_H, &x0, &y0, &x1, &y1);
        else x0 = px0, y0 = py0, x1 = px1, y1 = py1;
        if (had) {
            // the old place and the new together, if that's small; else each on its own
            int ux0 = x0 < px0 ? x0 : px0, uy0 = y0 < py0 ? y0 : py0, ux1 = x1 > px1 ? x1 : px1, uy1 = y1 > py1 ? y1 : py1;
            if ((ux1 - ux0) * (uy1 - uy0) <= BUF_W * BUF_H) draw_rect(ux0, uy0, ux1, uy1, v);
            else { draw_rect(px0, py0, px1, py1, v); if (v.show) draw_rect(x0, y0, x1, y1, v); }
        } else draw_rect(x0, y0, x1, y1, v);
        had = v.show;
        if (had) px0 = x0, py0 = y0, px1 = x1, py1 = y1;
        frames++;
    } else delay(4);   // the ball is on the other screen
    if (millis() - t_fps > 2000) {
        uint8_t f = (uint8_t)(frames * 1000 / (millis() - t_fps));
        send(RW_FPS, &f, 1);
        frames = 0, t_fps = millis();
    }
    if (millis() - heard_at > 3000) { have_table = false; redraw_all = true; tft.waitDMA(); waiting(); }   // the Cardputer went quiet
}
