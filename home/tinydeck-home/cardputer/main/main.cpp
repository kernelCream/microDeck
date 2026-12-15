// TinyDeck Home: the home screen and toolbox of the TinyDeck (Cardputer ADV + CYD).
//
//   Cardputer   the logic, the keyboard, the compact screen, Wi-Fi + BLE, IR, the SSH client
//   CYD         the big screen and touch, a second Wi-Fi radio and Classic Bluetooth (../cyd)
//
// It also switches the whole TinyDeck between the other firmwares installed beside it (launch.cpp).
#include "app.h"
#include "weather.h"
#include "hw.h"
#include "lcd.h"
#include "audio.h"
#include "imu.h"
#include "board.h"
#include "net.h"
#include "ui_common.h"
#include "view_home.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <vector>
#include <string.h>
#include <math.h>

Prefs g_prefs;
uint16_t Page::accent() { return sys::accent(); }

// ---------------------------------------------------------------- settings in flash
void prefs_load()
{
    memset(&g_prefs, 0, sizeof g_prefs);
    g_prefs.version = 1;
    g_prefs.bright_cp = 70;
    g_prefs.bright_cyd = 70;
    g_prefs.volume = 60;
    g_prefs.click = 1;
    g_prefs.sleep_min = 0;
    g_prefs.wifi_auto = 1;
    nvs_handle_t h;
    if (nvs_open("tdhome", NVS_READONLY, &h) == ESP_OK) {
        Prefs t;
        size_t n = sizeof t;
        if (nvs_get_blob(h, "prefs", &t, &n) == ESP_OK && n == sizeof t && t.version == 1) g_prefs = t;
        nvs_close(h);
    }
    hw::battery_load_cal();
}

void prefs_save()
{
    nvs_handle_t h;
    if (nvs_open("tdhome", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "prefs", &g_prefs, sizeof g_prefs);
    nvs_commit(h);
    nvs_close(h);
}

void apply_prefs()
{
    lcd::brightness(g_prefs.bright_cp);
    g_st.accent = g_prefs.accent;
    g_st.brightness_cyd = g_prefs.bright_cyd;
    g_st.volume = g_prefs.volume;
}

// ---------------------------------------------------------------- the page stack
static Screen s_screen(LCD_W, LCD_H, 15);

namespace nav {
static std::vector<Page *> s_stack;
// the whole frame in one buffer (no tearing) unless a page on the stack needs the memory
static void fit_screen(Page *incoming)
{
    bool heavy = incoming && incoming->heavy();
    for (Page *q : s_stack) heavy |= q->heavy();
    s_screen.set_full(!heavy);
    if (heavy) lcd::release_frame_buffers();   // (the whole-frame push's pieces: made again when it's back)
}
static std::vector<Page *> s_dead;
static bool s_changed = true;
void push(Page *p) { if (!s_stack.empty()) s_stack.back()->leave(); fit_screen(p); s_stack.push_back(p); p->enter(); s_changed = true; }
void pop()
{
    if (s_stack.size() <= 1) return;   // home stays
    Page *p = s_stack.back();
    p->leave();
    s_stack.pop_back();
    s_dead.push_back(p);
    fit_screen(nullptr);
    s_stack.back()->enter();
    s_changed = true;
}
void replace(Page *p)
{
    if (!s_stack.empty()) { s_stack.back()->leave(); s_dead.push_back(s_stack.back()); s_stack.pop_back(); }
    fit_screen(p);
    s_stack.push_back(p);
    p->enter();
    s_changed = true;
}
Page *top() { return s_stack.empty() ? nullptr : s_stack.back(); }
bool take_changed() { bool c = s_changed; s_changed = false; return c; }
void reap() { for (Page *p : s_dead) delete p; s_dead.clear(); }
}  // namespace nav

// ---------------------------------------------------------------- toasts
static char s_toast[64];
static int s_toast_kind;
static float s_toast_t;
void toast(int kind, const char *text, float secs)
{
    snprintf(s_toast, sizeof s_toast, "%s", text);
    s_toast_kind = kind;
    s_toast_t = secs;
    lnk::toast(kind, secs, text);
}

static void draw_toast(Gfx &g)
{
    if (s_toast_t <= 0) return;
    float a = fminf(1, s_toast_t * 4);   // slides away at the end
    int w = g.textw(s_toast, th::f_body()) + 24;
    if (w > 228) w = 228;
    int y = 135 - (int)(26 * th::ease_out(a));
    uint16_t c = s_toast_kind == 1 ? th::GOOD : s_toast_kind == 2 ? th::BAD : sys::accent();
    g.sround(120 - w / 2, y, w, 22, 11, th::CARD2);
    g.scircle(120 - w / 2 + 11, y + 11, 3, c);
    g.text(120 - w / 2 + 19, y + 11, s_toast, th::f_body(), th::TEXT, lgfx::middle_left);
}

// ---------------------------------------------------------------- the screensaver
// After 30 s without a key or a touch the Cardputer's screen goes off and the CYD shows a desk clock
// (shared/view_saver.h). The next key or touch only wakes it. Live tools (scans, the level, SSH...)
// stay on screen.
static constexpr float SAVER_AFTER_S = 30;
static float s_idle;            // seconds since the last key or touch
static bool s_saver;
static int s_wake_key = -1;     // the key that woke it: its repeats are swallowed too
static bool saver_allowed(Page *p)
{
    uint8_t id = p->page_id();
    return id == P_HOME || id == P_MENU || id == P_TEXT || id == P_IR;
}
static void saver_start()
{
    s_saver = true;
    lcd::brightness(0);
    lnk::page(P_SAVER);
}
static void saver_wake()
{
    s_saver = false;
    s_idle = 0;
    s_screen.invalidate();
    lcd::brightness(g_prefs.bright_cp);
    nav::s_changed = true;      // the CYD goes back to the page
}

// ---------------------------------------------------------------- the main loop
static void input_task(void *)
{
    for (;;) {
        kbd::poll();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// A frame is drawn and sent in bands: flash written meanwhile (an app's install) would stop it halfway, and
// the panel would show half of one frame and half of the next for as long as the write takes. The loop holds
// this mutex for each frame, a writer around its flash operations (ui_flash_hold).
static SemaphoreHandle_t s_frame_mx;
static volatile uint32_t s_frames_drawn;
static void frame_hold(bool on)
{
    if (!s_frame_mx) return;
    if (on) xSemaphoreTake(s_frame_mx, portMAX_DELAY);
    else xSemaphoreGive(s_frame_mx);
}
// A writer that let go and takes hold again at once would get the mutex back before the loop (waiting for
// it on the other core) does, and the screen would stand still for the whole install: so a writer first
// waits for a frame to be drawn since its last hold (at most 60 ms: the screen may be off).
void ui_flash_hold(bool on)
{
    static uint32_t seen = 0;
    static bool held_before = false;
    if (on) {
        for (int ms = 0; held_before && s_frames_drawn == seen && ms < 60; ms += 2) vTaskDelay(pdMS_TO_TICKS(2));
        frame_hold(true);
    } else {
        seen = s_frames_drawn, held_before = true;
        frame_hold(false);
    }
}

extern "C" void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    hw::init();
    lcd::init();
    prefs_load();
    lcd::brightness(g_prefs.bright_cp);
    kbd::init();
    imu::init();
    audio::init(32000);
    audio::set_volume(10);
    sound::start();
    sys::start();
    apply_prefs();
    lnk::start();
    net::start();
    weather::start();
    sdapps::start();
    xTaskCreatePinnedToCore(input_task, "input", 4096, nullptr, 15, nullptr, 0);
    s_screen.begin(&lcd::dev(), true);
    nav::push(make_home());
    ESP_LOGI("home", "free RAM %u B", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    s_frame_mx = xSemaphoreCreateMutex();
    int64_t last = esp_timer_get_time();
    float sync_t = 0, sample_t = 1;
    uint32_t frames = 0;
    for (;;) {
        int64_t now = esp_timer_get_time();
        float dt = (now - last) / 1e6f;
        last = now;
        if (dt > 0.1f) dt = 0.1f;
        Page *p = nav::top();
        // keys
        kbd::Event ev;
        while (kbd::next_event(&ev, 0)) {
            s_idle = 0;
            if (ev.repeat && ev.key == s_wake_key) continue;
            s_wake_key = -1;
            if (g_prefs.click && !ev.repeat) sound::click();
            if (s_saver) { s_wake_key = ev.key; saver_wake(); continue; }
            p->key(ev);
            p = nav::top();
        }
        // the CYD: touches, its vital signs, its radios' results
        lnk::In m;
        while (lnk::next(&m)) {
            if (m.type == L_TOUCH && m.len >= 3) {
                s_idle = 0;
                if (s_saver) saver_wake();
                else if (m.data[0] == p->page_id()) { p->touch(m.data[1], m.data[2]); sync_t = 0; }   // the CYD hears back at once
            }
            else if (m.type == L_SD_ACK) sdapps::from_cyd(m);
            else net::from_cyd(m);
            p = nav::top();
        }
        p->tick(dt);
        if (s_toast_t > 0) s_toast_t -= dt;
        s_idle += dt;
        if (!s_saver && s_idle >= SAVER_AFTER_S && saver_allowed(p)) saver_start();
        // the CYD follows the page (or shows the clock)
        bool changed = nav::take_changed();
        if (changed && s_saver) { saver_wake(); nav::take_changed(); }   // a page opened by itself: show it
        sync_t -= dt;
        if (s_saver) {
            if (lnk::take_req()) lnk::page(P_SAVER);
        } else if (changed) {
            lnk::page(p->page_id(), 0, 0, 0, nullptr);
            p->sync(true);
            sync_t = p->sync_every();
        } else if (sync_t <= 0) {
            p->sync(false);
            sync_t = p->sync_every();
        }
        if (!s_saver && lnk::take_req()) { home_send_list(); lnk::page(p->page_id()); p->sync(true); }   // the CYD (re)started: the home list too
        sample_t -= dt;
        if (sample_t <= 0) { sample_t = 1; sys::sample(); }
        // draw (only bands that changed are sent to the panel)
        if (s_saver) { nav::reap(); vTaskDelay(pdMS_TO_TICKS(45)); continue; }   // the screen is off
        int64_t r0 = esp_timer_get_time();
        frame_hold(true);
        s_screen.render([&](Gfx &g) { p->draw(g); draw_toast(g); }, 0, LCD_H, false, [] { lcd::lock(); }, [] { lcd::unlock(); });
        s_frames_drawn++;
        frame_hold(false);
        g_ui_busy_us += (uint32_t)(esp_timer_get_time() - r0);
        g_ui_frames++;
        nav::reap();
        frames++;
        // ~60 fps while something moves, ~20 otherwise
        // while something moves: the next frame at once (a frame is ~10 ms to draw and send); ~20 fps otherwise
        bool moving = p->animating() || s_toast_t > 0;
        {
            static uint32_t n, busy, t0;
            uint32_t ms = (uint32_t)(esp_timer_get_time() / 1000);
            if (moving) { n++; busy += (uint32_t)(esp_timer_get_time() - r0); }
            if (ms - t0 > 3000) {
                if (n > 10) ESP_LOGI("ui", "moving: %u fps, a frame takes %u ms", (unsigned)(n * 1000 / (ms - t0)), (unsigned)(busy / n / 1000));
                n = busy = 0;
                t0 = ms;
            }
        }
        vTaskDelay(pdMS_TO_TICKS(moving ? 1 : 45));
    }
}
