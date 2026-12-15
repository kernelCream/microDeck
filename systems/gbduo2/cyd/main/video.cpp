#include "video.h"
#include "ili9341.h"
#include "scaler.h"
#include "gbcore.h"
#include "sdkconfig.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <string.h>

namespace video {
namespace {

constexpr int BAND = 8;
constexpr uint16_t BLACK = 0x0000;

// One frame buffer (the CYD has no RAM for two): the emulator writes it, the display task follows it down
// a few lines behind, and the emulator starts a new picture only once the panel has the last one (a
// frame that would start earlier is run without a picture). At 80 MHz the panel takes ~13 ms for a
// whole frame, so at 60 frames a second it is always done in time.
uint16_t s_fb[GB_W * GB_H];
volatile int s_lines;             // lines of the frame being drawn written so far
volatile uint32_t s_seq;          // which frame the buffer holds
volatile bool s_reading;          // the display task is sending it
volatile bool s_writing;          // the emulator is drawing into it
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

TaskHandle_t s_task;
SemaphoreHandle_t s_panel;
uint16_t *s_band[3];
int s_bi;

volatile bool s_active, s_force, s_dim, s_turned, s_turn_req;
volatile int s_mode = scaler::SMOOTH, s_mode_req = -1;
volatile uint32_t s_shown;
volatile int s_progress = -1;

scaler::Plan s_plan;
scaler::Rows s_rows;
uint32_t s_shown_hash[GB_H];      // each source line as it is on the panel now
uint32_t s_new_hash[GB_H];

IRAM_ATTR void line_cb(int line)
{
    if (!s_writing) return;
    s_lines = line + 1;
    if ((line & 15) == 15) xTaskNotifyGive(s_task);
}

IRAM_ATTR uint32_t line_hash(const uint16_t *p)
{
    const uint32_t *w = (const uint32_t *)p;
    uint32_t h = 2166136261u;
    for (int i = 0; i < GB_W / 2; i++) h = (h ^ w[i]) * 16777619u;
    return h | 1;
}

void borders()
{
    const scaler::Plan &p = s_plan;
    if (p.oy > 0) lcd::fill(0, 0, lcd::W, p.oy, BLACK);
    if (p.oy + p.oh < lcd::H) lcd::fill(0, p.oy + p.oh, lcd::W, lcd::H - p.oy - p.oh, BLACK);
    if (p.ox > 0) lcd::fill(0, p.oy, p.ox, p.oh, BLACK);
    if (p.ox + p.ow < lcd::W) lcd::fill(p.ox + p.ow, p.oy, lcd::W - p.ox - p.ow, p.oh, BLACK);
}

// One frame from buffer b to the panel, following the emulator down the frame; only rows whose
// source lines changed since they were last sent (all of them when forced).
IRAM_ATTR void present(bool force)
{
    const scaler::Plan &p = s_plan;
    const uint16_t *fb = s_fb;
    const bool dim = s_dim;
    s_rows.reset();
    int hashed = 0;           // source lines hashed so far
    int run_y = -1, run_n = 0, band_n = 0;
    uint16_t *band = s_band[s_bi];
    for (int oy = 0; oy < p.oh; oy++) {
        int need = p.ys[oy] + (p.yw[oy] ? 1 : 0);
        while (s_lines <= need) ulTaskNotifyTake(pdTRUE, 1);   // the emulator is not there yet
        while (hashed <= need) {
            s_new_hash[hashed] = line_hash(fb + hashed * GB_W);
            hashed++;
        }
        int a = p.ys[oy];
        bool dirty = force || s_new_hash[a] != s_shown_hash[a] || (p.yw[oy] && s_new_hash[a + 1] != s_shown_hash[a + 1]);
        if (dirty) {
            if (run_y < 0 || run_y + run_n != oy) {   // a new run of rows: its own window
                if (band_n) { lcd::band(band, band_n * p.ow); s_bi = (s_bi + 1) % 3; band = s_band[s_bi]; band_n = 0; }
                lcd::window_begin(p.ox, p.oy + oy, p.ow, p.oh - oy);
                run_y = oy;
                run_n = 0;
            }
            scaler::row(p, s_rows, fb, oy, band + band_n * p.ow, dim);
            band_n++;
            run_n++;
            if (band_n == BAND) { lcd::band(band, band_n * p.ow); s_bi = (s_bi + 1) % 3; band = s_band[s_bi]; band_n = 0; }
        }
    }
    if (band_n) { lcd::band(band, band_n * p.ow); s_bi = (s_bi + 1) % 3; }
    lcd::wait();
    for (int y = hashed; y < GB_H; y++) s_new_hash[y] = line_hash(fb + y * GB_W);
    memcpy(s_shown_hash, s_new_hash, sizeof s_shown_hash);
}

#if CONFIG_IDF_TARGET_ESP32S3
// ---------------------------------------------------------------- the CYD-S3: frames in step with the refresh
// The panel is portrait: it refreshes its own rows, one after another, and each is a column of the landscape
// picture. Sent in landscape rows, the refresh always swept across a frame somewhere, and a game scrolling
// sideways showed a seam, old on one side and new on the other. Here a finished frame is copied aside (the
// emulator goes straight on to the next), the picture is scaled a column at a time straight into the panel's
// rows (bilinear works by columns as cheaply as by rows), and the rows go out as one DMA stream, started where
// the refresh can't meet them: a row written slower than the refresh shows one (the whole height, ~53 us
// against ~38.7) starts just after the refresh has passed the first; a faster one (a few changed rows) while
// the refresh is clear of them. Each refresh then shows all of one frame. (TinyDeck Home does the same.)
uint16_t *s_fb2;                   // the frame being sent
bool s_synced;                     // the refresh could be timed at start
float s_line_us = 38.7f;           // the refresh's time on one of the panel's rows
int s_lines_n = 324, s_refresh_us = 12550;
// for the log (USB): frames sent, time spent waiting for the refresh and sending, the last one's size
volatile uint32_t s_n_sent, s_us_wait, s_us_send, s_last_rows, s_last_w, s_last_start;

void measure_refresh()
{
    int hi = 0, wraps = 0, last = lcd::scanline();
    int64_t t0 = esp_timer_get_time(), first = 0, wrap_at = 0;
    while (wraps < 5 && esp_timer_get_time() - t0 < 200000) {
        int v = lcd::scanline();
        if (v > hi) hi = v;
        if (v < last - 100) { wrap_at = esp_timer_get_time(); if (!wraps) first = wrap_at; wraps++; }
        last = v;
    }
    s_synced = wraps >= 3 && hi >= 300 && hi < 400;
    if (s_synced) {
        s_lines_n = hi + 1;
        s_refresh_us = (int)((wrap_at - first) / (wraps - 1));
        s_line_us = (float)s_refresh_us / s_lines_n;
    }
    ESP_LOGI("video", "refresh %s: every %d us, %d rows, %.1f us a row", s_synced ? "timed" : "NOT timed", s_refresh_us, s_lines_n, s_line_us);
}

// waits until the refresh is where the panel's rows ra..rb (w pixels each) can be written without it meeting them
void wait_for_refresh(int ra, int rb, int w)
{
    if (!s_synced) return;
    const float L = s_line_us, row_us = w * 16.0f / (lcd::write_hz() / 1e6f) + 5.0f;
    const int N = s_lines_n;
    int hi = (int)(N + rb - (rb - ra) * row_us / L) - 20;
    if (hi > N) hi = N;
    if (hi < ra + 12) hi = ra + 12;
    const int64_t t0 = esp_timer_get_time();
    for (;;) {
        int s = lcd::scanline();
        bool ok = row_us < L * 0.9f ? (s < ra - 8 || s > rb + 2)   // faster: while the refresh is clear of them
                                    : (s >= ra + 2 && s < hi);     // slower: just after it has passed the first
        if (ok || esp_timer_get_time() - t0 > s_refresh_us + 2000) {
            s_last_start = (uint32_t)s;
            s_us_wait += (uint32_t)(esp_timer_get_time() - t0);
            return;
        }
    }
}

// The picture's column x (0..ow-1), its output rows [ya, yb), as one of the panel's rows: big-endian pixels in
// the panel's column order (the rows downwards, or upwards when turned).
IRAM_ATTR void column(const scaler::Plan &p, const uint16_t *fb, int x, int ya, int yb, bool up, bool dim, uint16_t *dst)
{
    const scaler::SpreadTab &t = scaler::spread_tab();
    const int sx = p.xs[x];
    const uint32_t w = p.xw[x];
    int sa = p.ys[ya], sb = p.ys[yb - 1] + 1;
    if (sb > GB_H - 1) sb = GB_H - 1;
    uint32_t h[GB_H];   // the source rows they need, at this column (spread)
    for (int sy = sa; sy <= sb; sy++) {
        const uint8_t *s = (const uint8_t *)(fb + sy * GB_W + sx);
        uint32_t a = t.lo[s[0]] | t.hi[s[1]];
        if (w) {
            uint32_t b = t.lo[s[2]] | t.hi[s[3]];
            a = ((a * (32 - w) + b * w) >> 5) & 0x07E0F81Fu;
        }
        h[sy] = a;
    }
    const int n = yb - ya;
    for (int i = 0; i < n; i++) {
        const int oy = up ? yb - 1 - i : ya + i;
        const int sy = p.ys[oy];
        const uint32_t v = p.yw[oy];
        uint32_t c = v ? ((h[sy] * (32 - v) + h[sy + 1] * v) >> 5) & 0x07E0F81Fu : h[sy];
        if (dim) c = (c >> 1) & 0x03E0780Fu;
        uint32_t q = (c | c >> 16) & 0xFFFF;
        dst[i] = (uint16_t)(q << 8 | q >> 8);
    }
}

void present_turned(bool force)
{
    const scaler::Plan &p = s_plan;
    const bool dim = s_dim;
    for (int y = 0; y < GB_H; y++) s_new_hash[y] = line_hash(s_fb2 + y * GB_W);
    int ya = p.oh, yb = 0;   // the output rows that changed
    for (int oy = 0; oy < p.oh; oy++) {
        int a = p.ys[oy];
        if (force || s_new_hash[a] != s_shown_hash[a] || (p.yw[oy] && s_new_hash[a + 1] != s_shown_hash[a + 1])) {
            if (oy < ya) ya = oy;
            yb = oy + 1;
        }
    }
    if (ya >= yb) return;
    // the panel's (c, r) is the picture's (319 - r, c) the usual way round, (r, 239 - c) turned
    const bool turned = lcd::turned_now();
    int ra, rb, ca, cb;
    if (!turned) ra = lcd::W - p.ox - p.ow, rb = lcd::W - 1 - p.ox, ca = p.oy + ya, cb = p.oy + yb - 1;
    else ra = p.ox, rb = p.ox + p.ow - 1, ca = lcd::H - p.oy - yb, cb = lcd::H - 1 - p.oy - ya;
    const int w = cb - ca + 1;
    wait_for_refresh(ra, rb, w);
    const int64_t t1 = esp_timer_get_time();
    lcd::portrait(true);
    lcd::window_begin(ca, ra, w, rb - ra + 1);
    for (int r = ra; r <= rb; r += BAND) {
        int rows = rb - r + 1 < BAND ? rb - r + 1 : BAND;
        uint16_t *b = s_band[s_bi];   // (the other two may still be on their way)
        for (int k = 0; k < rows; k++) {
            int x = turned ? r + k : lcd::W - 1 - (r + k);
            column(p, s_fb2, x - p.ox, ya, yb, turned, dim, b + k * w);
        }
        lcd::band(b, rows * w);
        s_bi = (s_bi + 1) % 3;
    }
    lcd::wait();
    lcd::portrait(false);
    memcpy(s_shown_hash, s_new_hash, sizeof s_shown_hash);
    s_us_send += (uint32_t)(esp_timer_get_time() - t1);
    s_n_sent++;
    s_last_rows = (uint32_t)(rb - ra + 1), s_last_w = (uint32_t)w;
}
#endif

void draw_progress()
{
    int pct = s_progress;
    const int x = 70, y = 118, w = 180, h = 4;
    if (pct < 0) { lcd::fill(x, y, w, h, BLACK); return; }
    int f = w * (pct > 100 ? 100 : pct) / 100;
    if (f) lcd::fill(x, y, f, h, 0xFFFF);                 // white: done
    if (f < w) lcd::fill(x + f, y, w - f, h, 0x8631);     // grey (#303438, byte-swapped): to go
}

void task(void *)
{
    int last_progress = -1;
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(30));
        if (!s_active) {
            // a cartridge coming in: a bar on black (otherwise the panel link owns the screen)
            int pr = s_progress;
            if (pr != last_progress) {
                xSemaphoreTake(s_panel, portMAX_DELAY);
                if (pr >= 0 && last_progress < 0) lcd::fill(0, 0, lcd::W, lcd::H, BLACK);
                last_progress = pr;
                draw_progress();
                xSemaphoreGive(s_panel);
            }
            continue;
        }
        last_progress = -1;
        bool force = false;
        xSemaphoreTake(s_panel, portMAX_DELAY);
        if (s_turn_req) {
            s_turn_req = false;
            lcd::set_rotation(s_turned);
            force = true;
        }
        if (s_mode_req >= 0) {
            s_mode = s_mode_req;
            s_mode_req = -1;
            scaler::make(s_plan, s_mode);
            force = true;
        }
        if (s_force) { s_force = false; force = true; }
        if (force) borders();
        // the frame in the buffer, unless it is already on the panel
        static uint32_t last_seq;
        bool go;
        portENTER_CRITICAL(&s_mux);
        uint32_t seq = s_seq;
        go = seq && (seq != last_seq || force);
        s_reading = go;
        portEXIT_CRITICAL(&s_mux);
        if (go) {
#if CONFIG_IDF_TARGET_ESP32S3
            if (s_fb2) {   // the whole frame first, copied aside: the emulator may start the next at once
                while (s_writing) ulTaskNotifyTake(pdTRUE, 1);
                memcpy(s_fb2, s_fb, sizeof s_fb);
                portENTER_CRITICAL(&s_mux);
                s_reading = false;
                portEXIT_CRITICAL(&s_mux);
                present_turned(force);
            } else
#endif
            present(force);
            last_seq = seq;
            s_shown++;
            portENTER_CRITICAL(&s_mux);
            s_reading = false;
            portEXIT_CRITICAL(&s_mux);
        }
        xSemaphoreGive(s_panel);
    }
}

}  // namespace

void init()
{
    s_panel = xSemaphoreCreateMutex();
    for (auto &b : s_band) b = (uint16_t *)heap_caps_malloc(scaler::PW * BAND * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    scaler::make(s_plan, s_mode);
    gbcore_line_cb = line_cb;
    gbcore_fb = s_fb;
#if CONFIG_IDF_TARGET_ESP32S3
    s_fb2 = (uint16_t *)heap_caps_malloc(sizeof s_fb, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    measure_refresh();
#endif
    xTaskCreatePinnedToCore(task, "video", 4096, nullptr, 10, &s_task, 0);
}

void start(int mode, bool turned)
{
    xSemaphoreTake(s_panel, portMAX_DELAY);
    lcd::link_end();
    s_mode_req = mode < 0 || mode >= scaler::MODES ? scaler::SMOOTH : mode;
    s_turned = turned;
    s_turn_req = true;
    s_dim = false;
    s_progress = -1;
    portENTER_CRITICAL(&s_mux);
    s_seq = 0;
    s_writing = false;
    s_lines = GB_H;
    portEXIT_CRITICAL(&s_mux);
    memset(s_fb, 0, sizeof s_fb);
    lcd::fill(0, 0, lcd::W, lcd::H, BLACK);
    s_force = true;
    s_active = true;
    xSemaphoreGive(s_panel);
    xTaskNotifyGive(s_task);
}

void stop()
{
    s_active = false;
    xSemaphoreTake(s_panel, portMAX_DELAY);   // the display task has finished its frame
    portENTER_CRITICAL(&s_mux);
    s_seq = 0;
    s_writing = false;
    portEXIT_CRITICAL(&s_mux);
    xSemaphoreGive(s_panel);
}

bool active() { return s_active; }

void stats(char *out, int n)
{
#if CONFIG_IDF_TARGET_ESP32S3
    static uint32_t n0, w0, s0;
    uint32_t k = s_n_sent - n0, wt = s_us_wait - w0, st = s_us_send - s0;
    n0 = s_n_sent, w0 = s_us_wait, s0 = s_us_send;
    snprintf(out, n, "video: %s, refresh %s (%d us, %d rows), %u frames sent, %u us waiting + %u us sending each; last %u x %u from line %u; mode %d %s",
             s_active ? "game" : "link", s_synced ? "timed" : "NOT timed", s_refresh_us, s_lines_n, (unsigned)k, (unsigned)(k ? wt / k : 0),
             (unsigned)(k ? st / k : 0), (unsigned)s_last_rows, (unsigned)s_last_w, (unsigned)s_last_start, s_mode, lcd::turned_now() ? "turned" : "usual");
#else
    snprintf(out, n, "video: %s", s_active ? "game" : "link");
#endif
}
void set_mode(int mode) { if (mode >= 0 && mode < scaler::MODES && mode != s_mode) { s_mode_req = mode; xTaskNotifyGive(s_task); } }
void set_rotation(bool turned) { if (turned != s_turned) { s_turned = turned; s_turn_req = true; xTaskNotifyGive(s_task); } }
void set_dim(bool dim)
{
    if (dim == s_dim) return;
    s_dim = dim;
    s_force = true;
    xTaskNotifyGive(s_task);
}
void progress(int pct)
{
    if (pct == s_progress) return;
    s_progress = pct;
    xTaskNotifyGive(s_task);
}
uint32_t shown() { return s_shown; }
void lock() { xSemaphoreTake(s_panel, portMAX_DELAY); }
void unlock() { xSemaphoreGive(s_panel); }

IRAM_ATTR int begin_frame()
{
    if (!s_active) return -1;
    bool ok;
    portENTER_CRITICAL(&s_mux);
    ok = !s_reading;   // the panel is still being fed from it: no picture this frame
    if (ok) {
        s_lines = 0;
        s_seq++;
        if (!s_seq) s_seq = 1;
        s_writing = true;
    }
    portEXIT_CRITICAL(&s_mux);
    if (!ok) return -1;
    gbcore_fb = s_fb;
    xTaskNotifyGive(s_task);   // the display task may start at once and follow the lines down
    return 0;
}

IRAM_ATTR void end_frame(int b)
{
    if (b < 0) return;
    s_writing = false;
    s_lines = GB_H;   // also when the game had the LCD off for part of it
    xTaskNotifyGive(s_task);
}

}  // namespace video
