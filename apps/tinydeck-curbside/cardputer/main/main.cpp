// CURBSIDE, the Cardputer: a parking game across both screens.
//
//   core 0   the game at 60 Hz (the keys, the car's physics at 480 Hz, the rules), the link to the CYD
//            (the frame's state 60 times a second)
//   core 1   this screen (the levels; the parking camera and the dash), the sound
//   the CYD  draws the lot (../cyd)
//
// Driving:  X accelerator   Z brake   , and . steer (right next to each other)   Space Drive/Reverse
//           (D and R straight to them)   Shift held: fine steering   H horn   Del start again
//           ` the levels   - and = volume   M the sensors' beeps on/off
// Levels:   ; . , / move   Enter drive   Tab the car (Shift Tab back)
// G0 held 2 s: back to TinyDeck Home
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "audio.h"
#include "sound.h"
#include "board.h"
#include "tdk_return.h"
#include "game.h"
#include "pack.h"
#include "dash.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>
#include <math.h>

using namespace cb;

// ---------------------------------------------------------------- the link to the CYD
static constexpr uart_port_t PORT = UART_NUM_1;
static volatile int s_cyd_fps = -1;
static volatile uint32_t s_heard;
static bool s_up;
static void link_start()
{
    uart_config_t cfg = {};
    cfg.baud_rate = PK_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(PORT, 1024, 4096, 0, nullptr, 0) != ESP_OK) return;
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    s_up = true;
}
static void link_send(uint8_t type, const void *p, int n)
{
    if (!s_up) return;
    static uint8_t buf[PK_MAXPAY + 8];
    int len = pk_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
}
static void link_poll()
{
    static PkParser ps;
    uint8_t rx[64];
    int n;
    while ((n = uart_read_bytes(PORT, rx, sizeof rx, 0)) > 0)
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!pk_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_heard = hw::millis();
            if (type == PK_INFO && len >= 1) s_cyd_fps = p[0];
        }
}

// ---------------------------------------------------------------- what's kept on the chip
static dash::Progress s_pr;
static int s_car, s_volume = 6;
static bool s_beeps = true;
static void load_saved()
{
    nvs_handle_t h;
    memset(&s_pr, 0, sizeof s_pr);
    if (nvs_open("curbside", NVS_READONLY, &h) != ESP_OK) return;
    size_t n = sizeof s_pr;
    if (nvs_get_blob(h, "prog", &s_pr, &n) != ESP_OK || n != sizeof s_pr) memset(&s_pr, 0, sizeof s_pr);
    uint8_t v;
    if (nvs_get_u8(h, "car", &v) == ESP_OK && v < NPLAYER) s_car = v;
    if (nvs_get_u8(h, "vol", &v) == ESP_OK && v <= 10) s_volume = v;
    if (nvs_get_u8(h, "beep", &v) == ESP_OK) s_beeps = v;
    nvs_close(h);
}
static void save()
{
    nvs_handle_t h;
    if (nvs_open("curbside", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "prog", &s_pr, sizeof s_pr);
    nvs_set_u8(h, "car", (uint8_t)s_car);
    nvs_set_u8(h, "vol", (uint8_t)s_volume);
    nvs_set_u8(h, "beep", s_beeps);
    nvs_commit(h);
    nvs_close(h);
}

// ---------------------------------------------------------------- the game
static Game s_g, s_snap;
static SemaphoreHandle_t s_mx;
static volatile int s_mode = dash::MODE_MENU, s_sel;
static volatile bool s_new_best;
static const char *s_toast;
static uint32_t s_toast_until;

static void toast(const char *t) { s_toast = t, s_toast_until = hw::millis() + 1100; }

static void input_task(void *)
{
    for (;;) {
        kbd::poll();
        vTaskDelay(pdMS_TO_TICKS(4));
    }
}

static bool car_open(int c) { return s_pr.total() >= PLAYER[c].stars; }

static void start_level(int lv)
{
    xSemaphoreTake(s_mx, portMAX_DELAY);
    s_g.load(lv, s_car);
    s_mode = dash::MODE_PLAY;
    s_new_best = false;
    xSemaphoreGive(s_mx);
    sound::post(sound::E_START);
}
static void show_menu_level()
{
    xSemaphoreTake(s_mx, portMAX_DELAY);
    if (s_g.level != s_sel || s_g.car != s_car || s_g.phase != PH_MENU) {
        s_g.load(s_sel, s_car);
    }
    s_g.phase = PH_MENU;
    s_mode = dash::MODE_MENU;
    xSemaphoreGive(s_mx);
}
// a park: keep the best of it
static void record()
{
    const Result &r = s_g.res;
    int lv = s_g.level;
    uint16_t cs = (uint16_t)fminf(r.time * 100, 65000);
    bool better = r.stars > s_pr.stars[lv] || !s_pr.best_cs[lv] || cs < s_pr.best_cs[lv];
    s_new_best = better && (s_pr.stars[lv] || s_pr.best_cs[lv]);
    if (r.stars > s_pr.stars[lv]) s_pr.stars[lv] = r.stars;
    if (!s_pr.best_cs[lv] || cs < s_pr.best_cs[lv]) s_pr.best_cs[lv] = cs;
    if ((uint8_t)r.acc > s_pr.best_acc[lv]) s_pr.best_acc[lv] = (uint8_t)r.acc;
    save();
}

static void game_task(void *)
{
    TickType_t last = xTaskGetTickCount();
    int64_t prev = esp_timer_get_time();
    static uint8_t pkt[PK_MAXPAY];
    uint8_t last_phase = PH_MENU;
    float result_wait = 0;
    int stars_sounded = 0;
    float near_prev = 9;
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(16));
        int64_t now = esp_timer_get_time();
        float dt = (now - prev) / 1e6f;
        prev = now;
        if (dt > 0.05f) dt = 0.05f;
        using namespace kbd;
        uint64_t h = held();
        bool shift = is_held(h, K_SHIFT);
        Keys k = {};
        Event e;
        while (next_event(&e, 0)) {
            if (e.key == K_MINUS || e.key == K_EQUAL) {
                s_volume += e.key == K_EQUAL ? 1 : -1;
                s_volume = s_volume < 0 ? 0 : s_volume > 10 ? 10 : s_volume;
                static char vt[16];
                strcpy(vt, "Volume ");
                if (s_volume == 10) strcpy(vt + 7, "10");
                else vt[7] = (char)('0' + s_volume), vt[8] = 0;
                toast(vt);
                sound::post(sound::E_CLICK);
                save();
                continue;
            }
            if (e.repeat && s_mode != dash::MODE_MENU) continue;
            if (s_mode == dash::MODE_MENU) {
                int sel = s_sel;
                switch (e.key) {
                    case K_SEMI: sel -= 5; break;
                    case K_DOT: sel += 5; break;
                    case K_COMMA: sel -= 1; break;
                    case K_SLASH: sel += 1; break;
                    case K_TAB:
                        if (!e.repeat) {
                            s_car = (s_car + (shift ? NPLAYER - 1 : 1)) % NPLAYER;
                            sound::post(sound::E_CLICK);
                            save();
                        }
                        break;
                    case K_ENTER: case K_SPACE:
                        if (e.repeat) break;
                        if (!s_pr.open(s_sel)) {
                            static char lt[24];
                            strcpy(lt, "Park level ");
                            int n = s_sel;   // the one before, 1-based
                            if (n >= 10) lt[11] = (char)('0' + n / 10), lt[12] = (char)('0' + n % 10), lt[13] = 0;
                            else lt[11] = (char)('0' + n), lt[12] = 0;
                            strcat(lt, " first");
                            toast(lt);
                            sound::post(sound::E_DENY);
                        }
                        else if (!car_open(s_car)) { toast("Earn more stars for this car"); sound::post(sound::E_DENY); }
                        else start_level(s_sel);
                        break;
                    default: break;
                }
                if (sel != s_sel && sel >= 0 && sel < NLEVELS) { s_sel = sel; sound::post(sound::E_CLICK); }
                continue;
            }
            switch (e.key) {
                case K_SPACE: if (s_mode == dash::MODE_PLAY) k.gear = true; break;
                case K_D: if (s_mode == dash::MODE_PLAY) k.to_d = true; break;
                case K_R:
                    if (s_mode == dash::MODE_PLAY) k.to_r = true;
                    else start_level(s_g.level);
                    break;
                case K_H: sound::post(sound::E_HORN); break;
                case K_M: s_beeps = !s_beeps; toast(s_beeps ? "Sensor beeps on" : "Sensor beeps off"); save(); break;
                case K_BS: start_level(s_g.level); break;
                case K_GRAVE: s_sel = s_g.level; show_menu_level(); sound::post(sound::E_CLICK); break;
                case K_ENTER:
                    if (s_mode == dash::MODE_RESULT) {
                        if (s_g.phase == PH_PARKED && s_g.level + 1 < NLEVELS) { s_sel = s_g.level + 1; start_level(s_sel); }
                        else start_level(s_g.level);
                    }
                    break;
                default: break;
            }
        }
        if (s_mode == dash::MODE_MENU) show_menu_level();
        k.gas = is_held(h, K_X);
        k.brake = is_held(h, K_Z);
        k.left = is_held(h, K_COMMA);
        k.right = is_held(h, K_DOT);
        k.fine = shift;
        if (s_mode == dash::MODE_MENU) k = Keys{};
        // a step of the game
        xSemaphoreTake(s_mx, portMAX_DELAY);
        if (s_mode != dash::MODE_MENU) s_g.step(dt, k);
        Game &g = s_g;
        if (g.shifted) sound::post(sound::E_GEAR);
        if (g.refused) { sound::post(sound::E_DENY); toast("Stop first"); }
        if (g.curb_bump) sound::post(sound::E_CURB);
        if (g.cone_bump) sound::post(sound::E_CONE);
        if (g.phase != last_phase) {
            if (g.phase == PH_CRASHED) sound::post(sound::E_CRASH, fminf(1, g.crash_v / 2));
            if (g.phase == PH_PARKED) { sound::post(g.res.perfect ? sound::E_PERFECT : sound::E_PARKED); record(); stars_sounded = 0; }
            result_wait = 0;
            last_phase = g.phase;
        }
        if (g.phase == PH_PARKED && stars_sounded < g.res.stars && g.since > 0.55f + stars_sounded * 0.28f) sound::post(sound::E_STAR, (float)stars_sounded++);
        if ((g.phase == PH_PARKED || g.phase == PH_CRASHED) && s_mode == dash::MODE_PLAY) {
            result_wait += dt;
            if (result_wait > 1.0f) s_mode = dash::MODE_RESULT;
        }
        // the sound: the engine, the tyres, the sensors
        sound::Live sl = {};
        const Car &c = g.w.car;
        sl.rpm = c.rpm, sl.load = c.torque, sl.speed = fabsf(c.u), sl.volume = s_volume;
        sl.skid = fmaxf(fmaxf(c.skid[0], c.skid[1]), fmaxf(c.skid[2], c.skid[3]));
        sl.engine = s_mode != dash::MODE_MENU;
        if (s_beeps && (g.phase == PH_DRIVE || g.phase == PH_READY) && (c.gear == G_R || c.gear == G_D)) {
            int from = c.gear == G_R ? 4 : 0;
            float nd = 9;
            for (int i = from; i < from + 4; i++) nd = fminf(nd, g.sens[i]);
            // the front ones only matter going slowly
            if (c.gear == G_D && fabsf(c.u) > 3) nd = 9;
            near_prev = nd;
            if (nd < 0.3f) sl.beep = -1;
            else if (nd < 1.5f) sl.beep = 0.1f + (nd - 0.3f) / 1.2f * 0.6f;
        }
        (void)near_prev;
        sound::set(sl);
        // to the CYD
        uint8_t extra = 0, best = s_pr.stars[g.level], need = 0;
        if (s_mode == dash::MODE_MENU && !s_pr.open(g.level)) extra |= PF_LOCKED, need = (uint8_t)g.level;
        if (s_new_best) extra |= PF_NEWBEST;
        int n = pack_state(g, extra, best, need, pkt);
        xSemaphoreGive(s_mx);
        link_poll();
        link_send(PK_STATE, pkt, n);
    }
}

// ---------------------------------------------------------------- this screen
static uint16_t s_fb[dash::W * dash::H];
static void ui_task(void *)
{
    dash::init();
    uint32_t t0 = hw::millis();
    for (;;) {
        uint32_t start = hw::millis();
        xSemaphoreTake(s_mx, portMAX_DELAY);
        memcpy(&s_snap, &s_g, sizeof s_g);
        int mode = s_mode;
        xSemaphoreGive(s_mx);
        dash::View v = {};
        v.mode = mode;
        v.g = &s_snap;
        v.pr = &s_pr;
        v.sel = s_sel;
        v.car = s_car;
        v.new_best = s_new_best;
        v.volume = s_volume;
        v.beeps = s_beeps;
        v.toast = s_toast && hw::millis() < s_toast_until ? s_toast : nullptr;
        v.cyd_fps = s_heard && hw::millis() - s_heard < 3000 ? s_cyd_fps : -1;
        v.t = (hw::millis() - t0) / 1000.0f;
        dash::draw(s_fb, v);
        lcd::lock();
        lcd::dev().pushImage(0, 0, dash::W, dash::H, (const lgfx::swap565_t *)s_fb);
        lcd::unlock();
        uint32_t took = hw::millis() - start;
        vTaskDelay(pdMS_TO_TICKS(took < 33 ? 33 - took : 1));
    }
}

extern "C" void app_main(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    load_saved();
    hw::init();
    lcd::init();
    lcd::brightness(80);
    kbd::init();
    audio::init(32000);
    audio::set_volume(10);
    link_start();
    tdk_return_start();   // hold G0 for 2 s: back to TinyDeck Home
    sound::start();
    s_mx = xSemaphoreCreateMutex();
    // open on the first level not yet three-starred
    for (s_sel = 0; s_sel < NLEVELS - 1 && s_pr.stars[s_sel] == 3; s_sel++) {}
    if (!s_pr.open(s_sel)) s_sel = 0;
    if (!car_open(s_car)) s_car = 0;
    s_g.load(s_sel, s_car);
    s_g.phase = PH_MENU;
    xTaskCreatePinnedToCore(input_task, "input", 4096, nullptr, 15, nullptr, 0);
    xTaskCreatePinnedToCore(game_task, "game", 12288, nullptr, 10, nullptr, 0);
    xTaskCreatePinnedToCore(ui_task, "ui", 8192, nullptr, 5, nullptr, 1);
    ESP_LOGI("curbside", "free RAM %u B", (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    for (;;) vTaskDelay(pdMS_TO_TICKS(1000));
}
