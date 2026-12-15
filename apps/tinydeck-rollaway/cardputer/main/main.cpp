// Rollaway, the Cardputer: it moves the ball (roll.h has the table), draws the lower screen and plays the
// sound; the CYD draws the upper screen from where the ball is.
//
//   physics (core 0, 500 steps a second): the tilt, the keys, the CYD's touches, the walls, and the link
//   render  (core 1): the lower screen, only the pixels around the ball, ~100 frames a second
//   sound   (core 1): the ball rolling (a rumble that follows its speed) and knocks on the walls
//
// Keys: tilt the deck to roll (from the way it's held when it starts; Z: level again); arrows push; Space kicks; Tab: the next ball; T: tilt on/off; F: tilt the
// other way; G: fit the screens (arrows: offset and gap, Enter keeps, Esc goes back); V: volume; H: help.
// Hold G0 for 2 s: back to TinyDeck Home.
#include "tdk_return.h"
#include "board.h"
#include "audio.h"
#include "hw.h"
#include "imu.h"
#include "kbd.h"
#include "lcd.h"
#include "roll.h"
#include "driver/uart.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <math.h>
#include <string.h>

static const char *TAG = "rollaway";

// ---------------------------------------------------------------- settings
struct Settings {
    uint32_t magic;
    float gap, off;
    uint8_t look, tilt, flip, vol;
    uint8_t sens;
    int8_t xa, xs, ya, ys;   // which accelerometer axis is right and down on the screens, and its sign
    uint8_t pad[3];
};
static Settings S;
static const uint32_t MAGIC = 0x524F4C32;   // "ROL2"
static void settings_load()
{
    nvs_handle_t h;
    size_t n = sizeof S;
    if (nvs_open("rollaway", NVS_READONLY, &h) == ESP_OK) {
        bool ok = nvs_get_blob(h, "set", &S, &n) == ESP_OK && n == sizeof S && S.magic == MAGIC;
        nvs_close(h);
        if (ok) return;
    }
    S = {MAGIC, RW_DEF_GAP, RW_DEF_OFF, LOOK_CANDY, 1, 0, 6, 10, 0, -1, 1, 1, {0, 0, 0}};
    // TinyDeck Tilt learned this deck's axes (its setup asks you to tilt it right, then down)? Then those
    if (nvs_open("tiltw", NVS_READONLY, &h) == ESP_OK) {
        uint8_t blob[128];
        size_t bn = sizeof blob;
        uint32_t m;
        if (nvs_get_blob(h, "save", blob, &bn) == ESP_OK && bn == 108 && (memcpy(&m, blob, 4), m == 0x544C5702) && blob[107]) {
            int8_t xa = (int8_t)blob[103], xs = (int8_t)blob[104], ya = (int8_t)blob[105], ys = (int8_t)blob[106];
            if (xa >= 0 && xa < 3 && ya >= 0 && ya < 3 && xa != ya && (xs == 1 || xs == -1) && (ys == 1 || ys == -1)) {
                S.xa = xa, S.xs = xs, S.ya = ya, S.ys = ys;
                ESP_LOGI(TAG, "tilt axes from Tilt: x %d%+d, y %d%+d", xa, xs, ya, ys);
            }
        }
        nvs_close(h);
    }
    // fitted for TinyDeck Pinball already? The same screens, so the same gap and offset
    struct { uint32_t magic; float gap, off; } pb;
    n = sizeof pb;
    if (nvs_open("pinball", NVS_READONLY, &h) == ESP_OK) {
        uint8_t blob[32];
        size_t bn = sizeof blob;
        if (nvs_get_blob(h, "set", blob, &bn) == ESP_OK && bn >= sizeof pb) {
            memcpy(&pb, blob, sizeof pb);
            if (pb.magic == 0x50425331 && pb.gap >= 0 && pb.gap < 60 && pb.off > -30 && pb.off < 30) { S.gap = pb.gap, S.off = pb.off; ESP_LOGI(TAG, "gap and offset from Pinball"); }
        }
        nvs_close(h);
    }
}
static void settings_save()
{
    nvs_handle_t h;
    if (nvs_open("rollaway", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "set", &S, sizeof S);
    nvs_commit(h);
    nvs_close(h);
}

// ---------------------------------------------------------------- the ball (physics task; others copy it)
struct Ball {
    float x, y, vx, vy;
    float q[4];
};
static Ball B = {RW_TOP_WMM / 2, RW_TOP_HMM / 2, 120, 260, {1, 0, 0, 0}};
static SemaphoreHandle_t s_mux;
static RwGeo G;
static float s_out[24];   // the table's outline
static int s_nout;
static volatile bool s_calib;
static volatile bool s_held;     // a finger on the CYD holds it
static volatile float s_speed;   // for the sound
static volatile bool s_hidden;   // between the screens (the sound goes muffled)
static void set_geo()
{
    G = rw_geo(S.gap, S.off);
    s_nout = rw_outline(G, s_out);
}

// ---------------------------------------------------------------- sound
static QueueHandle_t s_knocks;   // float: how hard
static void sound_task(void *)
{
    const int N = 256, RATE = 32000;
    static int16_t buf[N];
    float lp1 = 0, lp2 = 0, amp = 0;
    struct Voice { float t, vol, f; } v[4] = {};
    uint32_t rnd = 12345;
    for (;;) {
        float k;
        while (xQueueReceive(s_knocks, &k, 0) == pdTRUE) {
            int i = 0;
            for (int j = 1; j < 4; j++) if (v[j].vol < v[i].vol) i = j;
            v[i] = {0, k > 1 ? 1 : k, 620.0f + (esp_random() % 160)};
        }
        float want = s_speed / 650.0f;
        want = want > 1 ? 1 : want;
        float cut = 0.04f + 0.10f * want;           // the rumble: brighter as it speeds up
        if (s_hidden) cut *= 0.4f, want *= 0.5f;    // under the bezel: muffled
        for (int i = 0; i < N; i++) {
            amp += (want - amp) * 0.0008f;
            rnd = rnd * 1664525u + 1013904223u;
            float n = ((int32_t)rnd >> 8) / 8388608.0f;
            lp1 += (n - lp1) * cut;
            lp2 += (lp1 - lp2) * cut;
            float s = lp2 * amp * 2.6f;
            for (auto &w : v) {
                if (w.vol < 0.002f) continue;
                float e = expf(-w.t * 90.0f);
                s += (sinf(6.2832f * w.f * w.t) * 0.7f + sinf(6.2832f * w.f * 2.71f * w.t) * 0.25f * expf(-w.t * 200.0f)) * e * w.vol * 0.9f;
                w.t += 1.0f / RATE;
                if (e < 0.002f) w.vol = 0;
            }
            s = s > 1 ? 1 : s < -1 ? -1 : s;
            buf[i] = (int16_t)(s * 20000);
        }
        audio::write(buf, N, true);   // (the ring's pace is the sound's clock)
    }
}

// ---------------------------------------------------------------- the link
static constexpr uart_port_t PORT = UART_NUM_1;
static bool s_link_up;
static volatile uint32_t s_cyd_heard;
static volatile int s_cyd_fps;
static volatile bool s_send_table = true;
static void link_start()
{
    uart_config_t c = {};
    c.baud_rate = tdk_link_baud();   // 5 Mbaud to a CYD-S3, 2 to the classic CYD
    c.data_bits = UART_DATA_8_BITS;
    c.parity = UART_PARITY_DISABLE;
    c.stop_bits = UART_STOP_BITS_1;
    c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    c.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(PORT, 1024, 2048, 0, nullptr, 0) != ESP_OK) return;
    uart_param_config(PORT, &c);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    s_link_up = true;
}
static void send(uint8_t type, const void *p, int n)
{
    if (!s_link_up) return;
    uint8_t b[80];
    uart_write_bytes(PORT, b, rw_frame(b, type, p, n));
}

// ---------------------------------------------------------------- touch on the CYD
// A finger on the ball holds it (and throws it when it lets go); a swipe anywhere else flicks it that
// way; a tap sends it toward the tap.
struct Touch { bool down, grab; float x, y, sx, sy, vx, vy; uint32_t t0, tl; };
static Touch T;
static void on_touch(int state, int px, int py)
{
    float ppm = rw_ppm(0), x = px / ppm, y = py / ppm;
    uint32_t now = hw::millis();
    if (state == 1) {
        float dx = x - B.x, dy = y - B.y;
        T = {true, dx * dx + dy * dy < (RW_R * 2.2f) * (RW_R * 2.2f), x, y, x, y, 0, 0, now, now};
        return;
    }
    if (!T.down) return;
    float dt = (now - T.tl) / 1000.0f;
    if (state == 2) {
        if (dt > 0.004f) {   // the finger's speed, smoothed
            float k = 0.5f;
            T.vx += ((x - T.x) / dt - T.vx) * k, T.vy += ((y - T.y) / dt - T.vy) * k;
            T.tl = now;
        }
        T.x = x, T.y = y;
        return;
    }
    // up
    T.down = false;
    if (T.grab) return;   // (the physics lets go with the finger's speed)
    float sdx = x - T.sx, sdy = y - T.sy, d = sqrtf(sdx * sdx + sdy * sdy);
    xSemaphoreTake(s_mux, portMAX_DELAY);
    if (d > 4) {   // a swipe: that way, as fast as it went
        float k = 0.55f;
        B.vx += T.vx * k, B.vy += T.vy * k;
    } else {       // a tap: toward it
        float dx = x - B.x, dy = y - B.y, l = sqrtf(dx * dx + dy * dy) + 1e-3f;
        B.vx += dx / l * 320, B.vy += dy / l * 320;
    }
    xSemaphoreGive(s_mux);
}

// ---------------------------------------------------------------- physics
static bool inside(float x, float y)   // the centre, within the outline (even-odd)
{
    bool in = false;
    for (int i = 0, j = s_nout - 1; i < s_nout; j = i++) {
        float xi = s_out[2 * i], yi = s_out[2 * i + 1], xj = s_out[2 * j], yj = s_out[2 * j + 1];
        if ((yi > y) != (yj > y) && x < (xj - xi) * (y - yi) / (yj - yi) + xi) in = !in;
    }
    return in;
}
// the walls: the ball kept RW_R inside the outline; returns how hard it hit
static float collide()
{
    float hit = 0;
    for (int it = 0; it < 3; it++) {
        bool in = inside(B.x, B.y);
        for (int i = 0; i < s_nout; i++) {
            float ax = s_out[2 * i], ay = s_out[2 * i + 1], bx = s_out[(2 * i + 2) % (2 * s_nout)], by = s_out[(2 * i + 3) % (2 * s_nout)];
            float ex = bx - ax, ey = by - ay, l2 = ex * ex + ey * ey;
            if (l2 < 1e-8f) continue;
            float t = ((B.x - ax) * ex + (B.y - ay) * ey) / l2;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            float cx = ax + ex * t, cy = ay + ey * t, dx = B.x - cx, dy = B.y - cy, d = sqrtf(dx * dx + dy * dy);
            if (in && d >= RW_R) continue;
            float nx, ny;
            if (d < 1e-5f) { nx = -ey, ny = ex; float k = 1 / sqrtf(l2); nx *= k, ny *= k; if (!inside(cx + nx * 0.01f, cy + ny * 0.01f)) nx = -nx, ny = -ny; }
            else if (in) nx = dx / d, ny = dy / d;
            else nx = -dx / d, ny = -dy / d;   // through the wall: back to the inside
            float push = in ? RW_R - d : RW_R + d;
            B.x += nx * push, B.y += ny * push;
            float vn = B.vx * nx + B.vy * ny;
            if (vn < 0) {
                float tx = -ny, ty = nx, vt = B.vx * tx + B.vy * ty;
                vn = -vn * 0.55f, vt *= 0.94f;   // a bounce: a little life lost, a little grip on the wall
                B.vx = nx * vn + tx * vt, B.vy = ny * vn + ty * vt;
                hit = fmaxf(hit, vn / 0.55f);
            }
            in = inside(B.x, B.y);
        }
    }
    if (!inside(B.x, B.y)) { B.x = RW_TOP_WMM / 2, B.y = RW_TOP_HMM / 2, B.vx = B.vy = 0; }   // (lost: back on the table)
    return hit;
}
static float s_gx, s_gy;   // the tilt, g
static float s_raw[3];     // (the accelerometer as read, for the log)
static float s_n[3] = {0, 0, 1};   // "level": the way it was held at the start (Z: again)
static volatile int s_level = 30;   // readings to average for it (counts down)
static float s_nsum[3];
static float along(const float *a, int axis)   // the reading along an axis, made square to "level"
{
    float e[3] = {0, 0, 0};
    e[axis] = 1;
    float d = s_n[0] * e[0] + s_n[1] * e[1] + s_n[2] * e[2];
    for (int k = 0; k < 3; k++) e[k] -= d * s_n[k];
    float l = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] * e[2]);
    return l < 1e-3f ? 0 : (a[0] * e[0] + a[1] * e[1] + a[2] * e[2]) / l;
}
static void tilt_read()
{
    float a[3];
    if (!S.tilt || !imu::ok() || !imu::read(&a[0], &a[1], &a[2])) { s_gx = s_gy = 0; return; }
    s_raw[0] = a[0], s_raw[1] = a[1], s_raw[2] = a[2];
    if (s_level > 0) {   // still finding "level": a few readings, averaged
        for (int k = 0; k < 3; k++) s_nsum[k] += a[k];
        if (--s_level == 0) {
            float l = sqrtf(s_nsum[0] * s_nsum[0] + s_nsum[1] * s_nsum[1] + s_nsum[2] * s_nsum[2]);
            if (l > 0.3f) for (int k = 0; k < 3; k++) s_n[k] = s_nsum[k] / l;
            for (auto &v : s_nsum) v = 0;
        }
        s_gx = s_gy = 0;
        return;
    }
    int f = S.flip ? -1 : 1;
    float gx = f * S.xs * along(a, S.xa), gy = f * S.ys * along(a, S.ya);
    auto dead = [](float v) { float m = fabsf(v) - 0.012f; return m <= 0 ? 0.0f : (v > 0 ? m : -m); };
    s_gx = dead(gx), s_gy = dead(gy);
}
static void physics_task(void *)
{
    const float DT = 0.002f;
    int64_t next = esp_timer_get_time();
    int tick = 0;
    uint32_t last_move = hw::millis();
    static rw_parser_t ps;
    for (;;) {
        // the CYD: touches, and asking for everything
        uint8_t rx[64];
        int n = s_link_up ? uart_read_bytes(PORT, rx, sizeof rx, 0) : 0;
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!rw_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_cyd_heard = hw::millis() | 1;
            if (type == RW_REQ) s_send_table = true;
            else if (type == RW_TOUCH && len >= 5) on_touch(p[0], (int16_t)(p[1] | p[2] << 8), (int16_t)(p[3] | p[4] << 8));
            else if (type == RW_FPS && len >= 1) s_cyd_fps = p[0];
        }
        if (tick % 4 == 0) kbd::poll();
        if (tick % 5 == 0) tilt_read();
        uint64_t held = kbd::held();
        xSemaphoreTake(s_mux, portMAX_DELAY);
        float ax = s_gx * 9810.0f * (5.0f / 7.0f) * (S.sens / 10.0f) * 1.6f, ay = s_gy * 9810.0f * (5.0f / 7.0f) * (S.sens / 10.0f) * 1.6f;
        if (!s_calib) {
            const float P = 1100;
            if (kbd::is_held(held, kbd::K_SEMI)) ay -= P;
            if (kbd::is_held(held, kbd::K_DOT)) ay += P;
            if (kbd::is_held(held, kbd::K_COMMA)) ax -= P;
            if (kbd::is_held(held, kbd::K_SLASH)) ax += P;
        }
        bool grab = T.down && T.grab;
        s_held = grab;
        if (grab) {   // the finger holds it: a stiff spring to the finger, the walls still hold
            float kx = (T.x - B.x), ky = (T.y - B.y);
            B.vx = kx * 40 + T.vx * 0.3f, B.vy = ky * 40 + T.vy * 0.3f;
        } else {
            B.vx += ax * DT, B.vy += ay * DT;
            float v = sqrtf(B.vx * B.vx + B.vy * B.vy);
            if (v > 0) {   // rolling: a little drag, and a small steady resistance that lets it come to rest
                float dec = (28.0f + 0.22f * v) * DT;
                float nv = v > dec ? v - dec : 0;
                if (nv > 1600) nv = 1600;
                B.vx *= nv / v, B.vy *= nv / v;
            }
        }
        B.x += B.vx * DT, B.y += B.vy * DT;
        float hit = collide();
        rw_roll(B.q, B.vx, B.vy, DT);
        float sp = sqrtf(B.vx * B.vx + B.vy * B.vy);
        s_speed = sp;
        s_hidden = B.y > RW_TOP_HMM + RW_R && B.y < G.by0 - RW_R;
        Ball snap = B;
        xSemaphoreGive(s_mux);
        if (hit > 40) { float k = hit / 900.0f; xQueueSend(s_knocks, &k, 0); }
        if (sp > 15 || grab || fabsf(s_gx) + fabsf(s_gy) > 0.02f) last_move = hw::millis();
        else if (hw::millis() - last_move > 20000) {   // resting a long while: a little life
            float a = (esp_random() % 6283) / 1000.0f;
            xSemaphoreTake(s_mux, portMAX_DELAY);
            B.vx += cosf(a) * 380, B.vy += sinf(a) * 380;
            xSemaphoreGive(s_mux);
            last_move = hw::millis();
        }
        // the CYD: the ball 100 times a second while it's on (or near) the top screen, now and then otherwise
        bool near_top = snap.y < RW_TOP_HMM + RW_R * 2;
        if (tick % (near_top ? 5 : 50) == 0) {
            RwBallMsg m = {snap.x, snap.y, snap.vx, snap.vy, {snap.q[0], snap.q[1], snap.q[2], snap.q[3]}, S.look, (uint8_t)(grab ? RWB_HELD : 0), 0};
            send(RW_BALL, &m, sizeof m);
        }
        if (s_send_table || tick % 500 == 0) {
            s_send_table = false;
            RwTableMsg t = {S.gap, S.off, (uint8_t)s_calib, {0, 0, 0}};
            send(RW_TABLE, &t, sizeof t);
        }
        tick++;
        next += 2000;
        int64_t wait = next - esp_timer_get_time();
        if (wait > 1000) vTaskDelay(pdMS_TO_TICKS(wait / 1000));
        else if (wait < -20000) next = esp_timer_get_time();   // (fell behind: don't race to catch up)
        else taskYIELD();
    }
}

// ---------------------------------------------------------------- the lower screen
static LGFX_Sprite s_bg;             // the table and any words on it (panel byte order)
static volatile bool s_bg_dirty = true;
static char s_toast[40];
static uint32_t s_toast_until, s_help_until;
static void toast(const char *t, uint32_t ms = 1400)
{
    snprintf(s_toast, sizeof s_toast, "%s", t);
    s_toast_until = hw::millis() + ms;
    s_bg_dirty = true;
}
static void draw_bg()
{
    // the table, worked out once; the words on top
    rw_draw((uint16_t *)s_bg.getBuffer(), RW_BOT_W, 0, 0, RW_BOT_W, RW_BOT_H, 1, G, s_calib, RwView{false}, nullptr, 0, true);
    uint32_t now = hw::millis();
    s_bg.setTextDatum(lgfx::middle_center);
    if (s_calib) {
        char a[48];
        s_bg.setFont(&lgfx::fonts::DejaVu12);
        s_bg.setTextColor(0xFFFF);
        snprintf(a, sizeof a, "offset %.1f mm   gap %.1f mm", S.off, S.gap);
        s_bg.fillRoundRect(16, 88, 208, 40, 8, 0x18C3);
        s_bg.drawString(a, 120, 100);
        s_bg.setTextColor(0xAD55);
        s_bg.drawString("< > offset   ; . gap   Enter keeps", 120, 117);
    } else if (now < s_help_until) {
        s_bg.setFont(&lgfx::fonts::DejaVu12);
        s_bg.fillRoundRect(10, 82, 220, 48, 8, 0x18C3);
        s_bg.setTextColor(0xFFFF);
        s_bg.drawString("Tilt to roll it. Space kicks.", 120, 96);
        s_bg.setTextColor(0xAD55);
        s_bg.drawString("Tab ball  T tilt  G fit screens", 120, 115);
    }
    if (now < s_toast_until) {
        s_bg.setFont(&lgfx::fonts::DejaVu18);
        s_bg.setTextColor(0xFFFF);
        int w = s_bg.textWidth(s_toast) + 24;
        s_bg.fillRoundRect(120 - w / 2, 8, w, 28, 10, 0x18C3);
        s_bg.drawString(s_toast, 120, 23);
    }
}
// Two buffers: one is drawn while the other goes to the panel by DMA. A region bigger than a buffer goes
// in strips of rows.
static const int BUF_PX = 120 * RW_BOT_H;
static uint16_t *s_bufs[2];
static int s_cur;
static void draw_rect(int x0, int y0, int x1, int y1, const RwView &v)
{
    int w = x1 - x0, h = y1 - y0;
    if (w <= 0 || h <= 0) return;
    if (w * h > BUF_PX) {
        int rows = BUF_PX / w;
        for (int y = y0; y < y1; y += rows) draw_rect(x0, y, x1, y + rows < y1 ? y + rows : y1, v);
        return;
    }
    uint16_t *b = s_bufs[s_cur];
    rw_draw(b, w, x0, y0, x1, y1, 1, G, s_calib, v, (const uint16_t *)s_bg.getBuffer(), RW_BOT_W, true);
    LGFX_Device &d = lcd::dev();
    d.waitDMA();   // (the other buffer's frame is out)
    d.pushImageDMA(x0, y0, w, h, (const lgfx::swap565_t *)b);
    s_cur ^= 1;
}
static void render_task(void *)
{
    int px0 = 0, py0 = 0, px1 = 0, py1 = 0;   // what was drawn of the ball last time
    bool had = false;
    RwView last = {};
    uint32_t frames = 0, t_fps = hw::millis();
    bool toast_on = false, help_on = true;
    lcd::lock();
    lcd::dev().startWrite();   // the panel is this task's alone
    for (;;) {
        uint32_t now = hw::millis();
        if (now - t_fps > 5000) {   // (frames: only those drawn, so the rate while the ball is on this screen)
            xSemaphoreTake(s_mux, portMAX_DELAY);
            float bx = B.x, by = B.y;
            xSemaphoreGive(s_mux);
            ESP_LOGI(TAG, "lower screen %u frames/s, CYD %d fps, ball %.0f mm/s at %.1f, %.1f mm; accel %.2f %.2f %.2f g -> tilt %.3f %.3f",
                     (unsigned)(frames * 1000 / (now - t_fps)), s_cyd_fps, (double)s_speed, (double)bx, (double)by, (double)s_raw[0], (double)s_raw[1],
                     (double)s_raw[2], (double)s_gx, (double)s_gy);
            frames = 0, t_fps = now;
        }
        // words that came or went: the background again
        bool t_on = now < s_toast_until, h_on = now < s_help_until;
        if (t_on != toast_on || h_on != help_on) { toast_on = t_on, help_on = h_on; s_bg_dirty = true; }
        bool full = s_bg_dirty;
        if (full) { s_bg_dirty = false; lcd::dev().waitDMA(); draw_bg(); }
        xSemaphoreTake(s_mux, portMAX_DELAY);
        Ball b = B;
        int look = S.look;
        xSemaphoreGive(s_mux);
        RwView v = rw_view(1, G, b.x, b.y, b.q, look);
        // nothing new to show: wait a little
        bool same = v.show == last.show && fabsf(v.x - last.x) < 0.05f && fabsf(v.y - last.y) < 0.05f && v.look == last.look &&
                    fabsf(v.m[0] - last.m[0]) + fabsf(v.m[4] - last.m[4]) + fabsf(v.m[8] - last.m[8]) + fabsf(v.m[1] - last.m[1]) < 2e-4f;
        if (!full && (same || (!v.show && !had))) { vTaskDelay(pdMS_TO_TICKS(4)); continue; }
        last = v;
        if (full) draw_rect(0, 0, RW_BOT_W, RW_BOT_H, v);
        else {
            int x0, y0, x1, y1;
            if (v.show) rw_bounds(v, RW_BOT_W, RW_BOT_H, &x0, &y0, &x1, &y1);
            else x0 = px0, y0 = py0, x1 = px1, y1 = py1;
            if (had && v.show) {
                // the old place and the new together, if that's small; else each on its own
                int ux0 = x0 < px0 ? x0 : px0, uy0 = y0 < py0 ? y0 : py0, ux1 = x1 > px1 ? x1 : px1, uy1 = y1 > py1 ? y1 : py1;
                if ((ux1 - ux0) * (uy1 - uy0) <= (x1 - x0) * (y1 - y0) * 2) draw_rect(ux0, uy0, ux1, uy1, v);
                else { draw_rect(px0, py0, px1, py1, v); draw_rect(x0, y0, x1, y1, v); }
            } else if (had) draw_rect(px0, py0, px1, py1, v);
            else draw_rect(x0, y0, x1, y1, v);
        }
        had = v.show;
        if (had) rw_bounds(v, RW_BOT_W, RW_BOT_H, &px0, &py0, &px1, &py1);
        frames++;
        taskYIELD();
    }
}

// ---------------------------------------------------------------- keys
static void calibrate()
{
    float gap0 = S.gap, off0 = S.off;
    s_calib = true;
    s_send_table = true;
    s_bg_dirty = true;
    for (;;) {
        kbd::Event e;
        if (!kbd::next_event(&e, 50)) continue;
        bool changed = true;
        if (e.nav == kbd::N_LEFT) S.off += 0.25f;          // the Cardputer screen further left
        else if (e.nav == kbd::N_RIGHT) S.off -= 0.25f;
        else if (e.nav == kbd::N_UP) S.gap -= 0.5f;
        else if (e.nav == kbd::N_DOWN) S.gap += 0.5f;
        else if (e.key == kbd::K_ENTER) { settings_save(); toast("Fitted"); break; }
        else if (e.nav == kbd::N_BACK || e.key == kbd::K_G0 || e.key == kbd::K_G) { S.gap = gap0, S.off = off0; changed = true; xSemaphoreTake(s_mux, portMAX_DELAY); set_geo(); xSemaphoreGive(s_mux); break; }
        else changed = false;
        if (!changed) continue;
        S.gap = S.gap < 0 ? 0 : S.gap > 60 ? 60 : S.gap;
        S.off = S.off < -16 ? -16 : S.off > 16 ? 16 : S.off;
        xSemaphoreTake(s_mux, portMAX_DELAY);
        set_geo();
        xSemaphoreGive(s_mux);
        s_send_table = true;
        s_bg_dirty = true;
    }
    s_calib = false;
    s_send_table = true;
    s_bg_dirty = true;
}

extern "C" void app_main(void)
{
    tdk_return_start();   // from TinyDeck Home: hold G0 for 2 s to go back
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    settings_load();
    set_geo();
    s_mux = xSemaphoreCreateMutex();
    s_knocks = xQueueCreate(8, sizeof(float));
    hw::init();
    lcd::init();
    lcd::brightness(85);
    kbd::init();
    imu::init();
    audio::init(32000);
    audio::set_volume(S.vol);
    s_bg.setColorDepth(16);
    s_bg.setPsram(false);
    s_bg.createSprite(RW_BOT_W, RW_BOT_H);
    for (auto &p : s_bufs) p = (uint16_t *)heap_caps_malloc(BUF_PX * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    s_help_until = hw::millis() + 6000;
    link_start();
    xTaskCreatePinnedToCore(physics_task, "physics", 6144, nullptr, 20, nullptr, 0);
    xTaskCreatePinnedToCore(render_task, "lower", 6144, nullptr, 5, nullptr, 1);
    xTaskCreatePinnedToCore(sound_task, "sound", 4096, nullptr, 8, nullptr, 1);
    ESP_LOGI(TAG, "free RAM %u B; gap %.1f mm, offset %.1f mm", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (double)S.gap, (double)S.off);
    for (;;) {
        kbd::Event ev;
        if (!kbd::next_event(&ev, 50) || ev.repeat) continue;
        switch (ev.key) {
            case kbd::K_SPACE: {
                float a = (esp_random() % 6283) / 1000.0f;
                xSemaphoreTake(s_mux, portMAX_DELAY);
                B.vx += cosf(a) * 650, B.vy += sinf(a) * 650;
                xSemaphoreGive(s_mux);
                break;
            }
            case kbd::K_TAB: S.look = (S.look + 1) % LOOK_COUNT; settings_save(); toast(RW_LOOK_NAMES[S.look]); break;
            case kbd::K_T: S.tilt = !S.tilt; settings_save(); toast(S.tilt ? "Tilt on" : "Tilt off"); break;
            case kbd::K_F: S.flip = !S.flip; settings_save(); toast("Tilt the other way"); break;
            case kbd::K_V: S.vol = S.vol >= 10 ? 0 : S.vol + 2; audio::set_volume(S.vol); settings_save(); { char b[24]; snprintf(b, sizeof b, S.vol ? "Volume %d" : "Sound off", S.vol); toast(b); } break;
            case kbd::K_EQUAL: S.sens = S.sens < 20 ? S.sens + 1 : 20; settings_save(); { char b[24]; snprintf(b, sizeof b, "Tilt %d", S.sens); toast(b); } break;
            case kbd::K_MINUS: S.sens = S.sens > 1 ? S.sens - 1 : 1; settings_save(); { char b[24]; snprintf(b, sizeof b, "Tilt %d", S.sens); toast(b); } break;
            case kbd::K_Z: s_level = 30; toast("Level"); break;
            case kbd::K_H: s_help_until = hw::millis() + 6000; s_bg_dirty = true; break;
            case kbd::K_G: calibrate(); break;
            default: break;
        }
    }
}
