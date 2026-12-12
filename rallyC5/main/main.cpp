// TinyDeck Rally on one board: the NM-CYD-C5 (ESP32-C5) with its 2.8" touch screen. A test copy of
// apps/tinydeck-rally, where the game is split over the Cardputer (physics, menus, keys) and the CYD
// (the 3D stage). Here one RISC-V core does both:
//
//   physics task   the car at 500 Hz (game.cpp, unchanged apart from a snapshot for drawing)
//   input task     the touch panel (and tilt, with a sensor on CN1) -> the car's controls, 100 Hz
//   main task      the stage in 3D a band of rows at a time (render.cpp), pushed by DMA while the next
//                  band renders, with the driving screen drawn into each band; the touch menus
//   console        USB serial commands for testing without a finger (tap, hold, shot, stat)
#include "board.h"
#include "settings.h"
#include "touch.h"
#include "tilt.h"
#include "sound.h"
#include "input.h"
#include "game.h"
#include "stage.h"
#include "render.h"
#include "camera.h"
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "driver/gpio.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include <functional>

namespace F = lgfx::fonts;

// ---------------------------------------------------------------- the display
class LGFX : public lgfx::LGFX_Device {
    lgfx::Panel_ST7789 panel;
    lgfx::Bus_SPI bus;
    lgfx::Light_PWM light;

public:
    LGFX()
    {
        auto b = bus.config();
        b.spi_host = SPI2_HOST;
        b.spi_mode = 0;
        b.freq_write = 40000000;
        b.freq_read = 16000000;
        b.spi_3wire = false;
        b.use_lock = true;
        b.dma_channel = SPI_DMA_CH_AUTO;
        b.pin_sclk = PIN_SCK;
        b.pin_mosi = PIN_MOSI;
        b.pin_miso = -1;
        b.pin_dc = PIN_LCD_DC;
        bus.config(b);
        panel.setBus(&bus);
        auto p = panel.config();
        p.pin_cs = PIN_LCD_CS;
        p.pin_rst = -1;      // the panel resets with the chip
        p.pin_busy = -1;
        p.panel_width = 240;
        p.panel_height = 320;
        p.readable = false;
        p.invert = true;     // the factory firmware turns inversion on (IPS panel)
        p.rgb_order = false;
        p.bus_shared = false;
        panel.config(p);
        auto l = light.config();
        l.pin_bl = PIN_LCD_BL;
        l.invert = false;
        l.freq = 12000;
        l.pwm_channel = 0;
        light.config(l);
        panel.setLight(&light);
        setPanel(&panel);
    }
};
static LGFX tft;
static LGFX_Sprite canvas(&tft);   // the menus: a whole screen in PSRAM
static LGFX_Sprite over;           // the driving screen, drawn into each rendered band

namespace col {
constexpr uint16_t BG = 0x10A3, CARD = 0x2124, CARD2 = 0x31A6, LINE = 0x4228, TEXT = 0xEF5D, LABEL = 0xC618,
                   DIM = 0x9CD3, FAINT = 0x6B4D, ACCENT = 0xFC80, RED = 0xF206, YEL = 0xFE44, GRN = 0x3EA8;
}

// ---------------------------------------------------------------- settings
C5Settings cfg;
void cfg_load()
{
    cfg = {1, 0, 1, 0};
    nvs_handle_t h;
    if (nvs_open("rc5", NVS_READONLY, &h) != ESP_OK) return;
    C5Settings t;
    size_t n = sizeof t;
    if (nvs_get_blob(h, "set", &t, &n) == ESP_OK && n == sizeof t && t.version == 1) cfg = t;
    nvs_close(h);
}
void cfg_save()
{
    nvs_handle_t h;
    if (nvs_open("rc5", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "set", &cfg, sizeof cfg);
    nvs_commit(h);
    nvs_close(h);
}
static void apply_cfg()
{
    tft.setRotation(cfg.flip ? 3 : 1);
    touch::set_flip(cfg.flip);
    sound::set_on(cfg.sound);
}

static uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }

// ---------------------------------------------------------------- the test console
// tap X Y | hold X Y MS | swipe X0 Y0 X1 Y1 MS | shot | stat | skipcal | boot
static volatile bool s_shot_req, s_skip_cal, s_boot_req;
static uint16_t *s_shot;   // SW x SH, panel byte order (PSRAM)
static volatile int s_fps;
static volatile int s_ft[7];   // the last frame (us): setup, part 0, part 1, finish, bands, screen, all

static void dump_shot()
{
    if (!s_shot) return;
    printf("\nSHOT %d %d\n", SW, SH);
    static char line[SW * 4 + 2];
    static const char *hx = "0123456789abcdef";
    for (int y = 0; y < SH; y++) {
        const uint8_t *p = (const uint8_t *)(s_shot + y * SW);
        for (int i = 0; i < SW * 2; i++) { line[i * 2] = hx[p[i] >> 4]; line[i * 2 + 1] = hx[p[i] & 15]; }
        line[SW * 4] = 0;
        printf("%s\n", line);
        if ((y & 15) == 15) vTaskDelay(1);
    }
    printf("END\n");
}

static void console_task(void *)
{
    usb_serial_jtag_driver_config_t uc = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    uc.rx_buffer_size = 512;
    uc.tx_buffer_size = 4096;
    if (usb_serial_jtag_driver_install(&uc) == ESP_OK) usb_serial_jtag_vfs_use_driver();
    char buf[96];
    int n = 0;
    for (;;) {
        char c;
        while (usb_serial_jtag_read_bytes(&c, 1, 0) == 1) {
            if (c == '\r' || c == '\n') {
                buf[n] = 0;
                n = 0;
                int a, b, x1, y1, t;
                if (sscanf(buf, "tap %d %d", &a, &b) == 2) {
                    touch::inject(true, a, b);
                    vTaskDelay(pdMS_TO_TICKS(120));
                    touch::inject(false, 0, 0);
                    printf("ok tap\n");
                } else if (sscanf(buf, "hold %d %d %d", &a, &b, &t) == 3) {
                    touch::inject(true, a, b);
                    vTaskDelay(pdMS_TO_TICKS(t));
                    touch::inject(false, 0, 0);
                    printf("ok hold\n");
                } else if (sscanf(buf, "swipe %d %d %d %d %d", &a, &b, &x1, &y1, &t) == 5) {
                    for (int i = 0; i <= 10; i++) { touch::inject(true, a + (x1 - a) * i / 10, b + (y1 - b) * i / 10); vTaskDelay(pdMS_TO_TICKS(t / 10)); }
                    touch::inject(false, 0, 0);
                    printf("ok swipe\n");
                } else if (!strcmp(buf, "shot")) {
                    s_shot_req = true;
                } else if (!strcmp(buf, "bench")) {
                    if (!g_stage.pt) { game::load_stage(0); render_stage_changed(); }
                    static Car bc;
                    RoadPt p0 = g_stage.at(g_stage.start_s);
                    bc.place(p0.x, p0.z, g_stage.heading_at(g_stage.start_s));
                    Input bi;
                    bi.throttle = 1;
                    int64_t t0 = esp_timer_get_time();
                    for (int i = 0; i < 200; i++) bc.step(0.005f, bi);
                    int64_t t1 = esp_timer_get_time();
                    printf("bench car.step %.0f us (%.1f km/h after 0.4 s)\n", (t1 - t0) / 200.0, bc.kmh());
                } else if (!strcmp(buf, "skipcal")) {
                    s_skip_cal = true;
                } else if (!strcmp(buf, "boot")) {
                    s_boot_req = true;
                } else if (!strcmp(buf, "stat")) {
                    int px, py;
                    bool rd = touch::raw(&px, &py);
                    printf("stat fps %d physics %u us/step phase %d stage %d speed %.1f km/h gear %d race %.2f s along %.0f m "
                           "touch %s raw %d,%d tilt %s heap int %u psram %u\n",
                           s_fps, (unsigned)game::phys_us, (int)game::phase, game::stage_idx, fabsf(game::car.speed) * 3.6f, game::car.gear,
                           (float)game::race_t, (float)game::s_along, touch::ok() ? (rd ? "down" : "up") : "missing", rd ? px : -1, rd ? py : -1,
                           tilt::name(), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                           (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
                    printf("frame us: setup %d part0 %d part1 %d finish %d bands %d hud %d total %d\n", s_ft[0], s_ft[1], s_ft[2], s_ft[3], s_ft[4], s_ft[5], s_ft[6]);
                    printf("part us: near fill %u xf %u trees %u objects %u | far fill %u xf %u road %u | band parts: sky %u car %u road %u sprites %u terrain %u dust %u\n", (unsigned)g_rt[0], (unsigned)g_rt[1], (unsigned)g_rt[2], (unsigned)g_rt[3], (unsigned)g_rt[4], (unsigned)g_rt[5], (unsigned)g_rt[6],
                           (unsigned)g_rband[0], (unsigned)g_rband[1], (unsigned)g_rband[2], (unsigned)g_rband[3], (unsigned)g_rband[4], (unsigned)g_rband[5]);
                    { int tr, trees, parts; render_stats(&tr, &trees, &parts); printf("tris %d trees %d particles %d\n", tr, trees, parts); }
                    const touch::Cal &k = touch::cal();
                    printf("cal %s swap %d x=%.3f*u%+.1f y=%.3f*v%+.1f flip %d\n", touch::have_cal() ? "saved" : "default", k.swap, k.ax, k.bx, k.ay, k.by, cfg.flip);
                } else if (buf[0]) printf("? %s\n", buf);
            } else if (n < (int)sizeof buf - 1) buf[n++] = c;
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}

// the BOOT key: true once per press
static bool boot_pressed()
{
    static bool was = false;
    bool d = gpio_get_level((gpio_num_t)PIN_BOOT) == 0;
    bool r = (d && !was) || s_boot_req;
    was = d;
    s_boot_req = false;
    return r;
}

// ---------------------------------------------------------------- menus (whole screens, by touch)
static void push_canvas()
{
    canvas.pushSprite(0, 0);
    if (s_shot_req && s_shot) {
        memcpy(s_shot, canvas.getBuffer(), SW * SH * 2);
        s_shot_req = false;
        dump_shot();
    }
}

static void fmt_time(char *b, int n, float t)
{
    if (t < 0) t = 0;
    int m = (int)(t / 60);
    snprintf(b, n, "%d:%05.2f", m, t - m * 60);
}

struct Row {
    std::string label, value;
    uint16_t vcol = 0;     // 0: the usual grey
    bool dim = false;      // shown, not chosen (locked stages, notes)
};
enum { TAP_BACK = -1, TAP_RIGHT = -2 };
constexpr int HEAD = 40;

static void draw_header(const char *title, bool back, const char *right, int pressed)
{
    canvas.fillRect(0, 0, SW, HEAD, col::BG);
    int tx = 14;
    if (back) {
        uint16_t c = pressed == TAP_BACK ? col::ACCENT : col::LABEL;
        for (int k = 0; k < 2; k++) {
            canvas.drawLine(20 + k, 12, 12 + k, 20, c);
            canvas.drawLine(12 + k, 20, 20 + k, 28, c);
        }
        tx = 32;
    }
    canvas.setFont(&F::FreeSansBold12pt7b);
    canvas.setTextDatum(lgfx::middle_left);
    canvas.setTextColor(col::TEXT);
    canvas.drawString(title, tx, 20);
    if (right) {
        canvas.setFont(&F::Font2);
        canvas.setTextDatum(lgfx::middle_right);
        canvas.setTextColor(pressed == TAP_RIGHT ? col::ACCENT : col::DIM);
        canvas.drawString(right, SW - 12, 20);
    }
    canvas.drawFastHLine(0, HEAD - 1, SW, col::CARD2);
}

// A list of rows under a header: returns the row tapped, TAP_BACK (the back arrow or the BOOT key)
// or TAP_RIGHT (the header's button). A row lights up while the finger is on it and counts when the
// finger lifts on the same row.
static int list_screen(const char *title, bool back, const char *right, int rh, const std::function<void(std::vector<Row> &)> &build)
{
    std::vector<Row> rows;
    int pressed = -100, drawn_pressed = -101;
    bool was_down = false;
    uint32_t last_build = 0;
    for (;;) {
        bool dirty = false;
        if (ms() - last_build > 400 || pressed != drawn_pressed) {   // values can change under us (records)
            rows.clear();
            build(rows);
            last_build = ms();
            dirty = true;
        }
        if (dirty || s_shot_req) {
            canvas.fillScreen(col::BG);
            draw_header(title, back, right, pressed);
            for (int i = 0; i < (int)rows.size(); i++) {
                const Row &r = rows[i];
                int y = HEAD + i * rh;
                bool on = pressed == i && !r.dim;
                if (on) canvas.fillRect(0, y, SW, rh, col::CARD2);
                canvas.setFont(&F::Font2);
                canvas.setTextDatum(lgfx::middle_left);
                canvas.setTextColor(r.dim ? col::FAINT : on ? col::TEXT : col::LABEL);
                canvas.drawString(r.label.c_str(), 14, y + rh / 2);
                if (!r.value.empty()) {
                    canvas.setTextDatum(lgfx::middle_right);
                    canvas.setTextColor(on ? col::ACCENT : r.vcol ? r.vcol : col::DIM);
                    canvas.drawString(r.value.c_str(), SW - 14, y + rh / 2);
                }
                if (i < (int)rows.size() - 1) canvas.drawFastHLine(14, y + rh - 1, SW - 28, col::CARD);
            }
            push_canvas();
            drawn_pressed = pressed;
        }
        if (back && boot_pressed()) return TAP_BACK;
        int x, y;
        bool down = touch::read(&x, &y);
        int at = -100;
        if (down) {
            if (y < HEAD) at = back && x < 80 ? TAP_BACK : right && x > SW - 110 ? TAP_RIGHT : -100;
            else {
                int i = (y - HEAD) / rh;
                if (i >= 0 && i < (int)rows.size() && !rows[i].dim) at = i;
            }
        }
        if (down && !was_down) pressed = at;
        else if (down && at != pressed) pressed = -100;   // slid off it
        if (!down && was_down && pressed != -100) {
            int r = pressed;
            pressed = -100;
            return r;
        }
        if (!down) pressed = -100;
        was_down = down;
        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

// a screen of text; any tap (or BOOT) closes it
static void message_screen(const char *title, const std::vector<std::pair<std::string, std::string>> &lines)
{
    canvas.fillScreen(col::BG);
    draw_header(title, true, nullptr, -100);
    canvas.setFont(&F::Font0);
    for (int i = 0; i < (int)lines.size(); i++) {
        int y = HEAD + 10 + i * 15;
        canvas.setTextDatum(lgfx::top_left);
        canvas.setTextColor(col::ACCENT);
        canvas.drawString(lines[i].first.c_str(), 14, y);
        canvas.setTextColor(col::LABEL);
        canvas.drawString(lines[i].second.c_str(), 110, y);
    }
    push_canvas();
    int x, y;
    while (touch::read(&x, &y)) vTaskDelay(pdMS_TO_TICKS(15));
    for (;;) {
        if (boot_pressed()) break;
        if (s_shot_req) push_canvas();
        if (touch::read(&x, &y)) {
            while (touch::read(&x, &y)) vTaskDelay(pdMS_TO_TICKS(15));
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(15));
    }
}

static void centre_screen(const char *big, const char *small)
{
    canvas.fillScreen(col::BG);
    canvas.setTextDatum(lgfx::middle_center);
    canvas.setFont(&F::FreeSansBold12pt7b);
    canvas.setTextColor(col::TEXT);
    canvas.drawString(big, SW / 2, SH / 2 - 10);
    canvas.setFont(&F::Font2);
    canvas.setTextColor(col::DIM);
    canvas.drawString(small, SW / 2, SH / 2 + 16);
    push_canvas();
}

// ---- the touch setup: tap two crosses, work out the panel's axes
static bool wait_tap_raw(int *px, int *py)
{
    int x, y;
    while (touch::raw(&x, &y)) { if (s_skip_cal) return false; vTaskDelay(pdMS_TO_TICKS(10)); }
    while (!touch::raw(&x, &y)) {
        if (s_skip_cal) return false;
        if (s_shot_req) push_canvas();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    // average where the finger rests, until it lifts
    long sx = 0, sy = 0;
    int n = 0;
    while (touch::raw(&x, &y)) {
        if (n < 64) { sx += x; sy += y; n++; }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
    *px = (int)(sx / n), *py = (int)(sy / n);
    return true;
}

static void draw_cross(int x, int y, const char *msg)
{
    canvas.fillScreen(col::BG);
    canvas.drawFastHLine(x - 12, y, 25, col::TEXT);
    canvas.drawFastVLine(x, y - 12, 25, col::TEXT);
    canvas.setTextDatum(lgfx::middle_center);
    canvas.setFont(&F::FreeSansBold9pt7b);
    canvas.setTextColor(col::TEXT);
    canvas.drawString("Touch setup", SW / 2, SH / 2 - 14);
    canvas.setFont(&F::Font2);
    canvas.setTextColor(col::DIM);
    canvas.drawString(msg, SW / 2, SH / 2 + 10);
    push_canvas();
}

static void calibrate()
{
    if (!touch::ok()) {
        centre_screen("No touch panel found", "the CST816D did not answer on IO24/IO23");
        vTaskDelay(pdMS_TO_TICKS(3000));
        return;
    }
    s_skip_cal = false;
    const int T[2][2] = {{36, 36}, {SW - 36, SH - 36}};
    for (;;) {
        int p[2][2];
        bool ok = true;
        for (int k = 0; k < 2 && ok; k++) {
            draw_cross(T[k][0], T[k][1], k == 0 ? "tap the cross, top left" : "now the cross, bottom right");
            ok = wait_tap_raw(&p[k][0], &p[k][1]);
        }
        if (!ok) { ESP_LOGI("touch", "setup skipped"); return; }
        // the targets as they would be on an unturned screen
        float t[2][2];
        for (int k = 0; k < 2; k++) {
            t[k][0] = cfg.flip ? SW - 1 - T[k][0] : T[k][0];
            t[k][1] = cfg.flip ? SH - 1 - T[k][1] : T[k][1];
        }
        touch::Cal best = {};
        float best_err = 1e9f;
        for (int swap = 0; swap < 2; swap++) {
            float u0 = swap ? p[0][1] : p[0][0], u1 = swap ? p[1][1] : p[1][0];
            float v0 = swap ? p[0][0] : p[0][1], v1 = swap ? p[1][0] : p[1][1];
            if (fabsf(u1 - u0) < 40 || fabsf(v1 - v0) < 40) continue;
            touch::Cal c;
            c.swap = (uint8_t)swap;
            c.ax = (t[1][0] - t[0][0]) / (u1 - u0);
            c.bx = t[0][0] - c.ax * u0;
            c.ay = (t[1][1] - t[0][1]) / (v1 - v0);
            c.by = t[0][1] - c.ay * v0;
            float err = fabsf(logf(fabsf(c.ax))) + fabsf(logf(fabsf(c.ay)));   // a sane panel is close to 1:1
            if (fabsf(c.ax) > 0.4f && fabsf(c.ax) < 2.5f && fabsf(c.ay) > 0.4f && fabsf(c.ay) < 2.5f && err < best_err) best = c, best_err = err;
        }
        ESP_LOGI("touch", "taps %d,%d %d,%d -> swap %d x=%.3f*u%+.1f y=%.3f*v%+.1f", p[0][0], p[0][1], p[1][0], p[1][1], best.swap, best.ax,
                 best.bx, best.ay, best.by);
        if (best_err < 1e9f) {
            touch::set_cal(best);
            centre_screen("Touch is set up", "");
            vTaskDelay(pdMS_TO_TICKS(700));
            return;
        }
        centre_screen("That didn't work", "tap right on each cross");
        vTaskDelay(pdMS_TO_TICKS(1500));
    }
}

// ---------------------------------------------------------------- banners, beeps
static char s_banner[64];
static int s_banner_kind;
static uint32_t s_banner_until;
static void banner(int kind, float secs, const char *t)
{
    snprintf(s_banner, sizeof s_banner, "%s", t);
    s_banner_kind = kind;
    s_banner_until = ms() + (uint32_t)(secs * 1000);
}

static void announce()
{
    using namespace game;
    static int last_cd = -1, last_phase = -1;
    static float last_split[2];
    static const PaceNote *last_note;
    char b[64];
    if (phase == PH_COUNTDOWN) {
        int sec = (int)ceilf(countdown - 0.5f);
        if (sec != last_cd && sec <= 3) {
            last_cd = sec;
            if (sec > 0) { snprintf(b, sizeof b, "%d", sec); banner(3, 0.9f, b); sound::beep(800, 0.15f); }
        }
    } else last_cd = -1;
    if (phase == PH_RACE && last_phase == PH_COUNTDOWN) { banner(3, 0.8f, "GO"); sound::beep(1600, 0.4f); }
    for (int k = 0; k < 2; k++) {
        if (split_t[k] > 0 && last_split[k] == 0) {
            float best = S.best_split[stage_idx][k];
            char tb[16];
            fmt_time(tb, sizeof tb, split_t[k]);
            if (best > 0) snprintf(b, sizeof b, "Split %d  %s  %+.2f", k + 1, tb, split_t[k] - best);
            else snprintf(b, sizeof b, "Split %d  %s", k + 1, tb);
            banner(best > 0 && split_t[k] < best ? 1 : best > 0 ? 2 : 0, 3, b);
            sound::beep(1200, 0.12f);
        }
        last_split[k] = split_t[k];
    }
    if (phase == PH_FINISHED && last_phase == PH_RACE) {
        char tb[16];
        fmt_time(tb, sizeof tb, finish_t);
        int m = medal_for(stage_idx, finish_t);
        snprintf(b, sizeof b, "FINISH  %s  %s", tb, m ? medal_name(m) : "");
        banner(1, 6, b);
        sound::beep(1000, 0.6f);
    }
    if (phase == PH_RACE) {
        const PaceNote *n[1];
        float d[1];
        if (upcoming_notes(n, d, 1) && n[0] != last_note && d[0] < fmaxf(70.0f, fabsf(car.speed) * 4.5f)) {
            last_note = n[0];
            if (n[0]->dir != 0 || (n[0]->flags & (NF_JUMP | NF_CREST))) sound::beep(n[0]->grade <= 2 ? 1500 : n[0]->grade <= 4 ? 1100 : 800, 0.05f, 0.3f);
        }
    }
    last_phase = phase;
}

// ---------------------------------------------------------------- the driving screen
constexpr int UPH = BANDH * 2;   // a rendered band on the screen
static uint16_t *s_rb, *s_up;     // a band as rendered (RW x BANDH); doubled (SW x UPH)
static CamState s_cs;

static P3 p3(const V3 &v) { return P3(v.x, v.y, v.z); }
static void carview_of(const Car &c, CarView *cv)
{
    cv->pos = p3(c.pos);
    cv->r = p3(c.rot.r), cv->u = p3(c.rot.u), cv->f = p3(c.rot.f);
    for (int i = 0; i < 4; i++) {
        const Wheel &w = c.w[i];
        cv->comp[i] = w.comp;
        cv->steer[i] = w.steer;
        cv->spin[i] = fmodf(w.spin, 6.2831853f);
        cv->skid[i] = (uint8_t)lrintf(fminf(1, w.contact ? w.skid : 0) * 255);
        cv->surf[i] = w.surf;
    }
    cv->brake = game::in.brake > 0.1f;
    cv->reverse = c.gear < 0;
    cv->damage = c.damage;
}

static bool ghostview(CarView *g)
{
    using namespace game;
    float x, y, z, h, p, r;
    if (!S.ghost || phase != PH_RACE || !ghost_pose(race_t, &x, &y, &z, &h, &p, &r)) return false;
    const float d = 0.0174533f;
    h *= d, p *= d, r *= d;
    P3 f(sinf(h) * cosf(p), sinf(p), cosf(h) * cosf(p));
    P3 r0 = pnorm(pcross(P3(0, 1, 0), f));
    P3 u0 = pcross(f, r0);
    g->f = f;
    g->r = r0 * cosf(r) - u0 * sinf(r);
    g->u = pcross(f, g->r);
    g->pos = P3(x, y, z);
    for (int i = 0; i < 4; i++) { g->comp[i] = 0.07f; g->steer[i] = 0; g->spin[i] = 0; g->skid[i] = 0; g->surf[i] = 0; }
    g->brake = g->reverse = false;
    g->damage = 0;
    return true;
}

static const char *grade_word(int g)
{
    static const char *w[] = {"HAIRPIN", "1", "2", "3", "4", "5", "6", ""};
    return w[g < 8 ? g : 7];
}

// what the frame shows besides the stage, drawn into one band (rows by .. by + BANDH)
struct Hud {
    char time[16], delta[24], speed[8], gear[4], note[24], note2[40], fps[12];
    uint16_t delta_col, note_bg;
    bool note_on, tilt;
    int fx, fy, finger;
    float tiltv;
};
static Hud s_hud;

static void hud_prepare(const Car &c)
{
    using namespace game;
    Hud &h = s_hud;
    float t = phase == PH_FINISHED ? finish_t : race_t + penalty;
    if (phase == PH_COUNTDOWN) t = 0;
    fmt_time(h.time, sizeof h.time, t);
    h.delta[0] = 0;
    float best = S.best[stage_idx];
    int last = split_t[1] > 0 ? 1 : split_t[0] > 0 ? 0 : -1;
    if (phase == PH_FINISHED && best > 0 && !new_pb) {
        float d = finish_t - best;
        snprintf(h.delta, sizeof h.delta, "%+.2f", d);
        h.delta_col = d < 0 ? col::GRN : col::RED;
    } else if (phase == PH_FINISHED && new_pb) {
        snprintf(h.delta, sizeof h.delta, "new best");
        h.delta_col = col::GRN;
    } else if (last >= 0 && S.best_split[stage_idx][last] > 0) {
        float d = split_t[last] - S.best_split[stage_idx][last];
        snprintf(h.delta, sizeof h.delta, "S%d %+.2f", last + 1, d);
        h.delta_col = d < 0 ? col::GRN : col::RED;
    } else if (best > 0) {
        char tb[16];
        fmt_time(tb, sizeof tb, best);
        snprintf(h.delta, sizeof h.delta, "best %s", tb);
        h.delta_col = col::LABEL;
    }
    if (penalty > 0) { size_t l = strlen(h.delta); snprintf(h.delta + l, sizeof h.delta - l, "  +%.0fs", penalty); }
    snprintf(h.speed, sizeof h.speed, "%d", (int)fabsf(c.speed * 3.6f));
    if (c.gear < 0) strcpy(h.gear, "R");
    else if (c.gear == 0) strcpy(h.gear, "N");
    else snprintf(h.gear, sizeof h.gear, "%d", c.gear);
    // the next pace note
    const PaceNote *n[1];
    float d[1];
    h.note_on = (phase == PH_RACE || phase == PH_COUNTDOWN) && upcoming_notes(n, d, 1) > 0;
    if (h.note_on) {
        const PaceNote &p = *n[0];
        h.note_bg = p.grade <= 2 ? 0xA000 : p.grade <= 4 ? 0x8400 : 0x2945;
        if (p.flags & NF_FINISH) { h.note_bg = 0x03A0; snprintf(h.note, sizeof h.note, "FINISH"); }
        else if (p.dir == 0) snprintf(h.note, sizeof h.note, "%s", p.flags & NF_JUMP ? "JUMP" : "CREST");
        else if (p.grade > 0 && p.grade < 7) snprintf(h.note, sizeof h.note, p.dir < 0 ? "< L%d" : "R%d >", p.grade);
        else snprintf(h.note, sizeof h.note, "%s %s", p.dir < 0 ? "<" : ">", grade_word(p.grade));
        h.note2[0] = 0;
        if (p.flags & NF_TIGHTENS) strcat(h.note2, "tightens ");
        if (p.flags & NF_OPENS) strcat(h.note2, "opens ");
        if (p.flags & NF_LONG) strcat(h.note2, "long ");
        if (p.flags & NF_DONTCUT) strcat(h.note2, "don't cut ");
        size_t l = strlen(h.note2);
        snprintf(h.note2 + l, sizeof h.note2 - l, "%dm", (int)fmaxf(0, d[0]));
    }
    snprintf(h.fps, sizeof h.fps, "%d fps", s_fps);
    h.tilt = input::tilt_mode();
    h.tiltv = input::tilt();
    h.finger = input::finger(&h.fx, &h.fy);
}

static void hud_band(uint16_t *buf, int by)
{
    const Hud &h = s_hud;
    over.setBuffer(buf, SW, UPH, 16);
    auto rows = [&](int y, int hgt) { return y + hgt > by && y < by + UPH; };
    auto txt = [&](int x, int y, const char *t, const lgfx::IFont *f, uint16_t c, lgfx::textdatum_t d, bool shadow = true) {
        over.setFont(f);
        over.setTextDatum(d);
        if (shadow) { over.setTextColor(0x0000); over.drawString(t, x + 1, y + 1 - by); }
        over.setTextColor(c);
        over.drawString(t, x, y - by);
    };
    auto box = [&](int x, int y, int w, int hgt, int r, uint16_t c) { if (rows(y, hgt)) over.fillRoundRect(x, y - by, w, hgt, r, c); };
    // ---- top left: pause, the clock
    if (rows(0, 48)) {
        over.fillRect(10, 11 - by, 4, 14, col::LABEL);
        over.fillRect(18, 11 - by, 4, 14, col::LABEL);
        txt(32, 18, h.time, &F::FreeSansBold9pt7b, col::TEXT, lgfx::middle_left);
        if (h.delta[0]) txt(32, 36, h.delta, &F::Font0, h.delta_col, lgfx::middle_left);
        // top right: speed and gear (tap: camera)
        box(SW - 30, 6, 24, 24, 3, 0x0000);
        txt(SW - 18, 18, h.gear, &F::FreeSansBold9pt7b, col::TEXT, lgfx::middle_center, false);
        txt(SW - 36, 16, h.speed, &F::FreeSansBold12pt7b, col::TEXT, lgfx::middle_right);
        txt(SW - 36, 34, "km/h", &F::Font0, col::LABEL, lgfx::middle_right);
    }
    // ---- the next pace note, top centre
    if (h.note_on && rows(4, 40)) {
        box(110, 4, 100, 30, 4, h.note_bg);
        txt(160, 17, h.note, &F::FreeSansBold12pt7b, 0xFFFF, lgfx::middle_center, false);
        txt(160, 41, h.note2, &F::Font0, 0xFFE0, lgfx::middle_center);
    }
    // ---- banners
    if (s_banner[0] && ms() < s_banner_until) {
        if (s_banner_kind == 3) {
            if (rows(80, 60)) {
                box(120, 80, 80, 60, 6, 0x0000);
                txt(160, 110, s_banner, &F::FreeSansBold24pt7b, s_banner[0] == 'G' ? 0x07E0 : 0xFFE0, lgfx::middle_center, false);
            }
        } else if (rows(54, 26)) {
            uint16_t c = s_banner_kind == 1 ? 0x03A0 : s_banner_kind == 2 ? 0xA000 : 0x2124;
            box(30, 54, SW - 60, 26, 4, c);
            txt(160, 67, s_banner, &F::FreeSansBold9pt7b, 0xFFFF, lgfx::middle_center, false);
        }
    }
    // ---- the controls, along the bottom (grey; orange while in use)
    if (rows(input::BRAKE_Y, SH - input::BRAKE_Y)) {
        if (!h.tilt) {
            bool braking = h.finger && h.fx >= input::BRAKE_X0 && h.fx < input::BRAKE_X1 && h.fy >= input::BRAKE_Y;
            bool left = h.finger && !braking && h.fx < 148, right = h.finger && !braking && h.fx > 172;
            uint16_t lc = left ? col::ACCENT : col::LABEL, rc = right ? col::ACCENT : col::LABEL;
            for (int k = 0; k < 3; k++) {
                over.drawLine(24 + k, 200 - by, 12 + k, 212 - by, lc);
                over.drawLine(12 + k, 212 - by, 24 + k, 224 - by, lc);
                over.drawLine(SW - 26 - k, 200 - by, SW - 14 - k, 212 - by, rc);
                over.drawLine(SW - 14 - k, 212 - by, SW - 26 - k, 224 - by, rc);
            }
            int bx = input::BRAKE_X0 + 6, bw = input::BRAKE_X1 - input::BRAKE_X0 - 12;
            if (braking) box(bx, input::BRAKE_Y + 8, bw, 40, 4, col::ACCENT);
            else if (rows(input::BRAKE_Y + 8, 40)) over.drawRoundRect(bx, input::BRAKE_Y + 8 - by, bw, 40, 4, col::LABEL);
            txt(SW / 2, input::BRAKE_Y + 28, "BRAKE", &F::Font2, braking ? 0x0000 : col::LABEL, lgfx::middle_center, !braking);
        } else {
            bool l = h.finger && h.fx < 160, r = h.finger && h.fx >= 160;
            txt(14, 222, "BRAKE", &F::Font2, l ? col::ACCENT : col::LABEL, lgfx::middle_left);
            txt(SW - 14, 222, "HANDBRAKE", &F::Font2, r ? col::ACCENT : col::LABEL, lgfx::middle_right);
            // how far it is tilted
            if (rows(226, 6)) {
                over.drawFastHLine(110, 229 - by, 100, col::LABEL);
                int x = 160 + (int)(h.tiltv * 50);
                over.fillRect(x - 2, 226 - by, 5, 7, col::ACCENT);
            }
        }
        txt(4, SH - 6, h.fps, &F::Font0, col::FAINT, lgfx::middle_left, false);
    }
}

static void frame(float fdt)
{
    using namespace game;
    static Car c;
    snapshot(&c);
    CarView cv, gv;
    carview_of(c, &cv);
    bool ghost = ghostview(&gv);
    float shake = fminf(1, c.hit) + (cv.skid[0] > 200 ? 0.1f : 0);
    Camera cam = make_camera(cv, S.cam % CAM_COUNT, s_cs, fdt, shake);
    hud_prepare(c);
    float rdt = paused ? 0 : fdt;
    int64_t t0 = esp_timer_get_time();
    render_begin_setup(cam, &cv, ghost ? &gv : nullptr, rdt);
    int64_t t1 = esp_timer_get_time();
    render_begin_part(0);
    int64_t t2 = esp_timer_get_time();
    render_begin_part(1);
    int64_t t3 = esp_timer_get_time();
    render_begin_finish();
    int64_t t4 = esp_timer_get_time();
    int64_t tb = 0, th = 0;
    for (auto &r : g_rband) r = 0;
    bool shot = s_shot_req && s_shot;
    tft.startWrite();
    for (int bi = 0; bi < RH / BANDH; bi++) {
        int by = bi * BANDH;
        int64_t a = esp_timer_get_time();
        render_band(s_rb, by, 0, RW);
        int64_t b = esp_timer_get_time();
        tft.waitDMA();   // the last band has left s_up
        // every pixel doubled, then the driving screen on top at full resolution
        for (int y = 0; y < BANDH; y++) {
            const uint16_t *src = s_rb + y * RW;
            uint32_t *d = (uint32_t *)(s_up + y * 2 * SW);
            for (int x = 0; x < RW; x++) { uint32_t v = src[x]; d[x] = v | v << 16; }
            memcpy(s_up + (y * 2 + 1) * SW, d, SW * 2);
        }
        hud_band(s_up, by * 2);
        if (shot) memcpy(s_shot + by * 2 * SW, s_up, SW * UPH * 2);
        tft.pushImageDMA(0, by * 2, SW, UPH, (lgfx::swap565_t *)s_up);
        tb += b - a, th += esp_timer_get_time() - b;
    }
    tft.waitDMA();
    tft.endWrite();
    s_ft[0] = (int)(t1 - t0), s_ft[1] = (int)(t2 - t1), s_ft[2] = (int)(t3 - t2), s_ft[3] = (int)(t4 - t3), s_ft[4] = (int)tb, s_ft[5] = (int)th;
    s_ft[6] = (int)(esp_timer_get_time() - t0);
    if (shot) { s_shot_req = false; dump_shot(); }
}

// ---------------------------------------------------------------- the menus
static const char *const CAMS[CAM_COUNT] = {"Chase", "Near chase", "Bonnet", "Bumper", "Helicopter"};

static void help()
{
    if (input::tilt_mode())
        message_screen("Controls", {{"Steer", "tilt the board"},
                                    {"Throttle", "automatic"},
                                    {"Brake", "hold the left half"},
                                    {"Handbrake", "hold the right half"},
                                    {"Pause", "tap the top left (or BOOT)"},
                                    {"Camera", "tap the speed, top right"},
                                    {"Off the road", "back on it after 2 s, +5 s"},
                                    {"", ""},
                                    {"", "tap to close"}});
    else
        message_screen("Controls", {{"Steer", "hold left or right of centre"},
                                    {"", "further out turns more"},
                                    {"Throttle", "automatic (eases off on full lock)"},
                                    {"Brake", "hold BRAKE, bottom centre"},
                                    {"Reverse", "hold BRAKE when stopped"},
                                    {"Pause", "tap the top left (or BOOT)"},
                                    {"Camera", "tap the speed, top right"},
                                    {"Off the road", "back on it after 2 s, +5 s"},
                                    {"Tilt steering", "plug a motion sensor into CN1"},
                                    {"", "tap to close"}});
}

static void settings_menu()
{
    using namespace game;
    static const char *const AS[3] = {"Full (ABS, TC, help)", "Some (ABS)", "Off"};
    for (;;) {
        int r = list_screen("Settings", true, nullptr, 20, [](std::vector<Row> &v) {
            v.push_back({"Assists", AS[S.assists % 3]});
            v.push_back({"Camera", CAMS[S.cam % CAM_COUNT]});
            v.push_back({"Ghost of best run", S.ghost ? "On" : "Off"});
            Row st = {"Steering", !tilt::ok() ? "Touch (no tilt sensor)" : S.tilt ? std::string("Tilt, ") + tilt::name() : "Touch"};
            v.push_back(st);
            Row td = {"Tilt direction", S.tilt_inv ? "Inverted" : "Normal"};
            td.dim = !tilt::ok();
            v.push_back(td);
            Row ta = {"Tilt axis", cfg.tilt_axis ? "Sensor Y" : "Sensor X"};
            ta.dim = !tilt::ok();
            v.push_back(ta);
            v.push_back({"Sound", cfg.sound ? "On" : "Off"});
            v.push_back({"Screen", cfg.flip ? "Turned round" : "Normal"});
            v.push_back({"Set up touch again", ""});
            v.push_back({"Controls", ""});
        });
        switch (r) {
            case 0: S.assists = (uint8_t)((S.assists + 1) % 3); break;
            case 1: S.cam = (uint8_t)((S.cam + 1) % CAM_COUNT); s_cs.init = false; break;
            case 2: S.ghost ^= 1; break;
            case 3: if (tilt::ok()) { S.tilt ^= 1; input::center_tilt(); } break;
            case 4: S.tilt_inv ^= 1; break;
            case 5: cfg.tilt_axis ^= 1; input::center_tilt(); break;
            case 6: cfg.sound ^= 1; apply_cfg(); sound::beep(1000, 0.1f); break;
            case 7: cfg.flip ^= 1; apply_cfg(); break;
            case 8: calibrate(); break;
            case 9: help(); break;
            default:
                S.manual = 0;
                save_settings();
                cfg_save();
                return;
        }
    }
}

static void prepare_stage(int idx)
{
    char b[48];
    snprintf(b, sizeof b, "%s, %s", theme_name(STAGES[idx].theme), STAGES[idx].country);
    centre_screen(STAGES[idx].name, "building the stage...");
    uint32_t t0 = ms();
    if (idx != game::stage_idx || !g_stage.pt) {
        game::load_stage(idx);
        render_stage_changed();
    }
    ESP_LOGI("rally", "stage %d (%s) ready in %u ms", idx, STAGES[idx].name, (unsigned)(ms() - t0));
    centre_screen(STAGES[idx].name, b);
    vTaskDelay(pdMS_TO_TICKS(600));
}

// the list of stages; returns the one chosen
static int stage_menu()
{
    using namespace game;
    for (;;) {
        int r = list_screen("Rally", false, "Settings", 24, [](std::vector<Row> &v) {
            for (int i = 0; i < NSTAGES; i++) {
                char b[48];
                snprintf(b, sizeof b, "%d   %s", i + 1, STAGES[i].name);
                Row row = {b, ""};
                if (!unlocked(i)) row.value = "locked", row.dim = true;
                else if (S.best[i] <= 0) row.value = "new";
                else {
                    char tb[24];
                    fmt_time(tb, sizeof tb, S.best[i]);
                    int m = medal_for(i, S.best[i]);
                    row.value = std::string(tb) + "  " + (m ? medal_name(m) : "");
                    row.vcol = m ? medal_colour(m) : 0;
                }
                v.push_back(row);
            }
        });
        if (r == TAP_RIGHT) settings_menu();
        else if (r >= 0 && r < NSTAGES && unlocked(r)) return r;
    }
}

enum { GO_ON, GO_STAGES };

static int pause_menu()
{
    using namespace game;
    paused = true;
    input::set_driving(false);
    int res = GO_ON;
    for (bool again = true; again;) {
        again = false;
        int r = list_screen("Paused", true, nullptr, 34, [](std::vector<Row> &v) {
            char b[64];
            snprintf(b, sizeof b, "%s", STAGES[stage_idx].name);
            v.push_back({"Resume", b});
            v.push_back({"Restart the stage", ""});
            v.push_back({"Back on the road", "+5 s"});
            v.push_back({"Settings", ""});
            v.push_back({"Quit to the stages", ""});
        });
        switch (r) {
            case 1: go_countdown(); break;
            case 2: if (phase == PH_RACE) { reset_to_road(true); banner(2, 1.5f, "Back on the road: +5 s"); } break;
            case 3: settings_menu(); again = true; break;
            case 4: to_menu(); res = GO_STAGES; break;
            default: break;
        }
    }
    paused = false;
    s_cs.init = false;
    input::set_driving(res == GO_ON);
    return res;
}

static int finish_menu()
{
    using namespace game;
    input::set_driving(false);
    int st = stage_idx;
    bool next_ok = st + 1 < NSTAGES && unlocked(st + 1);
    int r = list_screen("Finished", false, nullptr, 34, [&](std::vector<Row> &v) {
        char tb[16], b[48];
        fmt_time(tb, sizeof tb, finish_t);
        int m = medal_for(st, finish_t);
        snprintf(b, sizeof b, "%s%s", m ? medal_name(m) : "no medal", new_pb ? ", new best" : "");
        Row t = {tb, b};
        t.dim = true;
        t.vcol = m ? medal_colour(m) : 0;
        v.push_back(t);
        v.push_back({"Run it again", ""});
        Row n = {"Next stage", next_ok ? STAGES[st + 1].name : "locked"};
        n.dim = !next_ok;
        v.push_back(n);
        v.push_back({"Stages", ""});
    });
    if (r == 1) { go_countdown(); input::set_driving(true); return GO_ON; }
    if (r == 2 && next_ok) { prepare_stage(st + 1); go_countdown(); input::set_driving(true); return GO_ON; }
    to_menu();
    return GO_STAGES;
}

// the stage, until the player leaves it
static void drive()
{
    using namespace game;
    s_cs.init = false;
    input::set_driving(true);
    uint32_t last = ms(), fps_t = ms(), frames = 0, finished_at = 0;
    for (;;) {
        input::Event e;
        while ((e = input::next_event()) != input::EV_NONE) {
            if (e == input::EV_PAUSE) { if (pause_menu() == GO_STAGES) return; last = ms(); }
            else if (e == input::EV_CAMERA) {
                S.cam = (uint8_t)((S.cam + 1) % CAM_COUNT);
                s_cs.init = false;
                banner(0, 1.2f, CAMS[S.cam]);
            }
        }
        if (boot_pressed()) { if (pause_menu() == GO_STAGES) return; last = ms(); }
        uint32_t now = ms();
        float fdt = fminf(0.1f, (now - last) / 1000.0f);
        last = now;
        announce();
        frame(fdt);
        frames++;
        if (now - fps_t >= 1000) { s_fps = (int)(frames * 1000 / (now - fps_t)); fps_t = now; frames = 0; }
        if (phase == PH_FINISHED) {
            if (!finished_at) finished_at = now;
            if (now - finished_at > 4000) {
                finished_at = 0;
                save_settings();
                if (finish_menu() == GO_STAGES) return;
                last = ms();
            }
        } else finished_at = 0;
        vTaskDelay(1);   // the idle task's moment
    }
}

extern "C" void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    gpio_config_t io = {};
    io.pin_bit_mask = 1ULL << PIN_BOOT;
    io.mode = GPIO_MODE_INPUT;
    io.pull_up_en = GPIO_PULLUP_ENABLE;
    gpio_config(&io);
    cfg_load();
    tft.init();
    tft.setBrightness(200);
    sound::init();
    apply_cfg();
    canvas.setColorDepth(16);
    canvas.setPsram(true);
    canvas.createSprite(SW, SH);
    over.setColorDepth(16);
    s_shot = (uint16_t *)heap_caps_malloc(SW * SH * 2, MALLOC_CAP_SPIRAM);
    s_rb = (uint16_t *)heap_caps_malloc(RW * BANDH * 2, MALLOC_CAP_INTERNAL);
    s_up = (uint16_t *)heap_caps_malloc(SW * UPH * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    centre_screen("Rally", "starting...");
    xTaskCreate(console_task, "console", 8192, nullptr, 3, nullptr);
    stage_noise_init();
    render_init();
    game::load_settings();
    game::S.manual = 0;   // no gear buttons here: automatic
    touch::init();
    tilt::init();
    if (!tilt::ok()) game::S.tilt = 0;
    {   // how long one physics step takes on this core
        g_stage.build(0);
        static Car bc;
        RoadPt p0 = g_stage.at(g_stage.start_s);
        bc.place(p0.x, p0.z, g_stage.heading_at(g_stage.start_s));
        Input bi;
        bi.throttle = 1;
        int64_t t0 = esp_timer_get_time();
        for (int i = 0; i < 200; i++) bc.step(0.005f, bi);
        ESP_LOGI("rally", "car.step %.0f us", (esp_timer_get_time() - t0) / 200.0);
        volatile float sink = 0;
        RoadHit rh;
        t0 = esp_timer_get_time();
        for (int i = 0; i < 200; i++) sink = sink + g_stage.ground(p0.x + i * 0.05f, p0.z);
        int64_t t1 = esp_timer_get_time();
        for (int i = 0; i < 200; i++) { g_stage.road(p0.x + i * 0.05f, p0.z, &rh); sink = sink + rh.d; }
        int64_t t2 = esp_timer_get_time();
        for (int i = 0; i < 200; i++) sink = sink + g_stage.natural(p0.x + i * 0.05f, p0.z);
        int64_t t3 = esp_timer_get_time();
        for (int i = 0; i < 200; i++) sink = sink + sqrtf(sink + i) * 1.0001f + sink / (i + 1.5f);
        int64_t t4 = esp_timer_get_time();
        ESP_LOGI("rally", "ground %.1f us, road %.1f us, natural %.1f us, sqrt+div %.2f us", (t1 - t0) / 200.0, (t2 - t1) / 200.0,
                 (t3 - t2) / 200.0, (t4 - t3) / 200.0);
        g_stage.release();
    }
    game::start();
    input::start();
    ESP_LOGI("rally", "render memory %s; free internal %u, PSRAM %u", render_memory_ok() ? "ok" : "FAILED",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    if (!render_memory_ok()) { centre_screen("Out of memory", "the renderer could not start"); for (;;) vTaskDelay(1000); }
    if (!touch::have_cal()) calibrate();
    sound::beep(1200, 0.08f, 0.5f);
    for (;;) {
        int st = stage_menu();
        prepare_stage(st);
        game::go_countdown();
        drive();
        game::save_settings();
    }
}
