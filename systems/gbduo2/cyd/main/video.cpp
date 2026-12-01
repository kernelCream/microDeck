#include "video.h"
#include "ili9341.h"
#include "scaler.h"
#include "gbcore.h"
#include "esp_attr.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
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
