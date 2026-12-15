// TinyDeck GPS: is the GPS module working? It listens on the Grove port (the module's TX on G1 or G2, at
// any of the usual baud rates: it tries them until NMEA comes in), then shows the fix, the satellites in
// view with their signal, and the raw sentences (Tab). Every sentence also goes to the USB console.
// The top screen (CYD-S3) gets the same twice a second over the link and draws a sky plot of it.
// A compass too (compass.h): the GPS course while you move, the gyro while you turn, the sun (S) or you (N).
// Keys: Tab the fix / compass / more (time, sun, trip) / raw, R look for the module again,
// N the top of the deck faces north now, S it points at the sun now. Hold G0 for 2 s to go back to Home.
#include "board.h"
#include "gfx.h"
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "compass.h"
#include "fun.h"
#include "imu.h"
#include "esp_timer.h"
#include "gps_link.h"
#include "nmea.h"
#include "tdk_return.h"
#include "driver/gpio.h"
#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include <algorithm>
#include <stdio.h>
#include <string.h>

#define GPS_UART UART_NUM_2   // (UART1 is the CYD link's in every app)

static const int PINS[2] = {PIN_GROVE_1, PIN_GROVE_2};
static const int BAUDS[] = {9600, 115200, 38400, 57600, 19200, 4800};
static const int NCAND = 2 * (int)(sizeof BAUDS / sizeof BAUDS[0]);
static const int LISTEN_MS = 1600;   // a 1 Hz module sends a burst every second

// ---------------------------------------------------------------- shared between the GPS task and the screen
static const int RAW_N = 10;
struct State {
    Gps gps;
    bool locked;              // NMEA is coming in on pin/baud
    int pin, baud;
    uint32_t bytes[2];        // bytes heard on G1 / G2 while looking
    uint32_t last_ok;
    char raw[RAW_N][84];
    int raw_n;
    // gathered from the fixes, once a second
    struct {
        uint32_t at, ttff_ms;
        bool have_last, have_start, have_alt;
        double last_lat, last_lon, start_lat, start_lon, trip_m;
        float top_kmh, alt_lo, alt_hi;
    } acc;
    Compass cmp;
};
static State S;
static SemaphoreHandle_t s_mux;
static volatile bool s_rescan;

// ---------------------------------------------------------------- what the fix comes to
static bool has_fix(const Gps &p, uint32_t now) { return now - p.fix_at < 3000 && (p.quality > 0 || p.rmc_valid) && p.have_pos; }
static void sat_counts(const Gps &p, uint32_t now, int *inview, int *heard, int *best)
{
    *inview = *heard = *best = 0;
    for (int k = 0; k < SYS_N; k++) {
        if (now - p.sys[k].at > 5000) continue;
        *inview += p.sys[k].n;
        for (int i = 0; i < p.sys[k].n; i++)
            if (p.sys[k].sat[i].snr > 0) ++*heard, *best = std::max(*best, (int)p.sys[k].sat[i].snr);
    }
}

// a fix's worth for the trip, the start, the heights (called with the state locked, after each sentence)
static void acc_update(State &s, uint32_t now)
{
    const Gps &g = s.gps;
    auto &a = s.acc;
    if (!has_fix(g, now) || now - a.at < 900) return;
    a.at = now;
    if (!a.ttff_ms) a.ttff_ms = now ? now : 1;
    if (!a.have_start) { a.have_start = true; a.start_lat = g.lat; a.start_lon = g.lon; }
    if (!a.have_last) { a.have_last = true; a.last_lat = g.lat; a.last_lon = g.lon; }
    // a step counts once it's clearly more than the fix wanders standing still
    double d = fun_dist(a.last_lat, a.last_lon, g.lat, g.lon), noise = std::max(5.0, g.hdop * 4.0);
    if (d > noise) { a.trip_m += d; a.last_lat = g.lat; a.last_lon = g.lon; }
    if (g.have_speed && g.hdop < 5 && g.speed_kmh < 500) a.top_kmh = std::max(a.top_kmh, g.speed_kmh);
    cmp_gps(s.cmp, g.have_speed, g.speed_kmh, g.course, g.hdop, imu::ok(), now);
    if (g.have_alt && g.quality > 0 && g.fix_type != 2) {
        if (!a.have_alt) { a.have_alt = true; a.alt_lo = a.alt_hi = g.alt; }
        a.alt_lo = std::min(a.alt_lo, g.alt), a.alt_hi = std::max(a.alt_hi, g.alt);
    }
}

// Home's time zone (NVS "tdhome"/"prefs", as Home's app.h has it)
struct HomePrefs {
    uint32_t version;
    uint8_t accent, bright_cp, bright_cyd, volume, click, sleep_min, wifi_auto, tz_idx;
    int16_t tz_min;   // minutes east of UTC
    uint8_t dst, pad[3];
};
static bool s_have_tz;
static int s_tz_min;   // daylight saving in
static void read_tz()
{
    nvs_handle_t h;
    if (nvs_open("tdhome", NVS_READONLY, &h) != ESP_OK) return;
    HomePrefs p;
    size_t n = sizeof p;
    if (nvs_get_blob(h, "prefs", &p, &n) == ESP_OK && n == sizeof p && p.version == 1) {
        s_have_tz = true;
        s_tz_min = p.tz_min + (p.dst ? 60 : 0);
    }
    nvs_close(h);
}

// everything besides the fix, for both screens
static void make_stats(const State &s, uint32_t now, GlStats *o)
{
    const Gps &g = s.gps;
    const auto &a = s.acc;
    *o = {};
    o->have_tz = s_have_tz;
    o->tz_min = (int16_t)s_tz_min;
    int off = s_have_tz ? s_tz_min : 0;
    if (g.have_time) {
        int32_t sec = g.hh * 3600 + g.mm * 60 + g.ss + off * 60;
        int32_t days = g.have_date ? fun_days(2000 + g.yy, g.mo, g.dd) : 0;
        days += (int32_t)floor(sec / 86400.0);
        sec = ((sec % 86400) + 86400) % 86400;
        o->have_local = s_have_tz;
        o->lhh = sec / 3600, o->lmm = sec / 60 % 60, o->lss = sec % 60;
        if (g.have_date) {
            int y, m, d;
            fun_civil(days, &y, &m, &d);
            o->have_ldate = true;
            o->lwday = (uint8_t)fun_wday(days), o->ldd = (uint8_t)d, o->lmo = (uint8_t)m, o->lyy = (uint16_t)y;
        }
    }
    if (g.have_pos && g.have_time && g.have_date) {
        int doy = fun_days(2000 + g.yy, g.mo, g.dd) - fun_days(2000 + g.yy, 1, 1) + 1;
        double um = g.hh * 60 + g.mm + g.ss / 60.0, rise, set, el, az;
        o->have_sun = true;
        o->polar = !fun_sun_times(doy, g.lat, g.lon, &rise, &set);
        if (!o->polar) {
            o->rise_min = (int16_t)(((int)lround(rise) + off) % 1440 + 1440) % 1440;
            o->set_min = (int16_t)(((int)lround(set) + off) % 1440 + 1440) % 1440;
        }
        fun_sun_now(doy, um, g.lat, g.lon, &el, &az);
        o->sun_elev = (float)el, o->sun_az = (float)az;
    }
    if (a.have_start) {
        o->have_trip = true;
        o->trip_m = (float)a.trip_m, o->top_kmh = a.top_kmh;
        o->have_start = true;
        o->start_m = (float)fun_dist(a.start_lat, a.start_lon, g.lat, g.lon);
        o->start_bearing = (float)fun_bearing(a.start_lat, a.start_lon, g.lat, g.lon);
    }
    if (a.have_alt) o->have_alt = true, o->alt_lo = a.alt_lo, o->alt_hi = a.alt_hi;
    if (g.have_pos) fun_grid(g.lat, g.lon, o->grid);
    if (a.ttff_ms) o->have_ttff = true, o->ttff_s = (uint16_t)std::min<uint32_t>(a.ttff_ms / 1000, 65535);
    o->acc_m = g.hdop * 2.5f;
    o->moving = g.have_speed && g.speed_kmh > 3;
    o->course = g.course;
    for (int k = 0; k < SYS_N; k++) {
        if (now - g.sys[k].at > 5000) continue;
        o->sys_view[k] = (uint8_t)g.sys[k].n;
        for (int i = 0; i < g.sys[k].n; i++)
            if (gps_used(g, k, g.sys[k].sat[i].prn, now)) o->sys_used[k]++;
    }
}

static void listen_on(int c)
{
    int pin = PINS[c % 2], baud = BAUDS[c / 2];
    uart_set_baudrate(GPS_UART, baud);
    uart_set_pin(GPS_UART, UART_PIN_NO_CHANGE, pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)pin, GPIO_PULLUP_ONLY);   // a loose wire reads idle, not noise
    uart_flush_input(GPS_UART);
    xSemaphoreTake(s_mux, portMAX_DELAY);
    S.pin = pin, S.baud = baud;
    xSemaphoreGive(s_mux);
}

static void gps_task(void *)
{
    uart_config_t c = {};
    c.baud_rate = BAUDS[0];
    c.data_bits = UART_DATA_8_BITS;
    c.parity = UART_PARITY_DISABLE;
    c.stop_bits = UART_STOP_BITS_1;
    c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    c.source_clk = UART_SCLK_DEFAULT;
    ESP_ERROR_CHECK(uart_driver_install(GPS_UART, 4096, 0, 0, nullptr, 0));
    ESP_ERROR_CHECK(uart_param_config(GPS_UART, &c));
    // receive only: no TX pin, so nothing drives a wire that might be the module's TX
    int cand = 0, good = 0;
    uint32_t t0 = hw::millis();
    listen_on(cand);
    static NmeaLine L;
    static uint8_t buf[256];
    char line[100];
    static char out[8][100];   // to the console after the lock is let go (USB can be slow with no PC there)
    for (;;) {
        int n = uart_read_bytes(GPS_UART, buf, sizeof buf, pdMS_TO_TICKS(20));
        uint32_t now = hw::millis();
        int nout = 0;
        xSemaphoreTake(s_mux, portMAX_DELAY);
        if (n > 0 && !S.locked) S.bytes[cand % 2] += n;
        for (int i = 0; i < n; i++) {
            int r = nmea_feed(L, (char)buf[i], line, sizeof line);
            if (r < 0) { S.gps.bad++; continue; }
            if (!r) continue;
            S.gps.good++;
            good++;
            S.last_ok = now;
            nmea_parse(S.gps, line, now);
            strncpy(S.raw[S.raw_n % RAW_N], line, sizeof S.raw[0] - 1);
            S.raw_n++;
            if (nout < 8) memcpy(out[nout++], line, sizeof line);
            acc_update(S, now);
        }
        bool next = false;
        if (s_rescan) { s_rescan = false; next = true; cand = -1; S.bytes[0] = S.bytes[1] = 0; }
        else if (!S.locked && good >= 2) {
            S.locked = true;
            printf("GPS: NMEA on G%d at %d baud\n", S.pin, S.baud);
        } else if (S.locked && now - S.last_ok > 4000) {   // went quiet: look again, from this pin and baud
            printf("GPS: quiet for 4 s, looking again\n");
            next = true;
            cand--;
        } else if (!S.locked && now - t0 > LISTEN_MS) next = true;
        if (next) {
            S.locked = false;
            cand = (cand + 1) % NCAND;
            good = 0;
            t0 = now;
            L.in = false;
        }
        xSemaphoreGive(s_mux);
        for (int i = 0; i < nout; i++) printf("%s\n", out[i]);
        if (next) listen_on(cand);
    }
}

// ---------------------------------------------------------------- the gyro, 100 times a second
static void imu_task(void *)
{
    int64_t t0 = esp_timer_get_time();
    for (;;) {
        vTaskDelay(pdMS_TO_TICKS(10));
        float a[3], g[3];
        if (!imu::read(a, g)) continue;
        int64_t t = esp_timer_get_time();
        float dt = (t - t0) / 1e6f;
        t0 = t;
        if (dt > 0.1f) dt = 0.1f;
        xSemaphoreTake(s_mux, portMAX_DELAY);
        cmp_imu(S.cmp, a, g, dt);
        xSemaphoreGive(s_mux);
    }
}

// ---------------------------------------------------------------- the link to the top screen
static constexpr uart_port_t LINK = UART_NUM_1;
static bool s_link_up;
static void link_start()
{
    uart_config_t c = {};
    c.baud_rate = tdk_link_baud();   // 5 Mbaud to a CYD-S3, 2 to the classic CYD
    c.data_bits = UART_DATA_8_BITS;
    c.parity = UART_PARITY_DISABLE;
    c.stop_bits = UART_STOP_BITS_1;
    c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    c.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(LINK, 1024, 2048, 0, nullptr, 0) != ESP_OK) return;
    uart_param_config(LINK, &c);
    uart_set_pin(LINK, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    s_link_up = true;
}
static void link_send(uint8_t type, const void *p, int n)
{
    static uint8_t b[GL_MAX_PAYLOAD + 7];
    if (s_link_up) uart_write_bytes(LINK, b, gl_frame(b, type, p, n));
}
static void link_task(void *)
{
    static State s;
    static gl_parser_t ps;
    uint32_t last = 0, last_cmp = 0;
    for (;;) {
        uint8_t rx[64];
        int n = uart_read_bytes(LINK, rx, sizeof rx, pdMS_TO_TICKS(10));
        bool asked = false;
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (gl_feed(&ps, rx[i], &type, &p, &len) && type == GL_REQ) asked = true;
        }
        uint32_t now = hw::millis();
        if (now - last_cmp >= 100) {   // the compass turns smoothly up there
            last_cmp = now;
            xSemaphoreTake(s_mux, portMAX_DELAY);
            Compass c = S.cmp;
            xSemaphoreGive(s_mux);
            GlCompass m = {c.have, (uint8_t)c.src, imu::ok(), c.moving_gps, (uint16_t)std::min<uint32_t>((now - c.set_at) / 1000, 65535),
                           (uint8_t)cmp_error(c, now), c.heading};
            link_send(GL_COMPASS, &m, sizeof m);
        }
        if (!asked && now - last < 500) continue;
        last = now;
        xSemaphoreTake(s_mux, portMAX_DELAY);
        s = S;
        xSemaphoreGive(s_mux);
        const Gps &g = s.gps;
        GlFix f = {};
        int inview, heard, best;
        sat_counts(g, now, &inview, &heard, &best);
        f.state = !s.locked ? GLS_LOOKING : has_fix(g, now) ? GLS_FIX : GLS_TALKING;
        f.fix_type = (uint8_t)g.fix_type;
        f.used = (uint8_t)g.used, f.inview = (uint8_t)inview, f.heard = (uint8_t)heard, f.best = (uint8_t)best;
        f.have_time = g.have_time, f.hh = g.hh, f.mm = g.mm, f.ss = g.ss;
        f.have_date = g.have_date, f.dd = g.dd, f.mo = g.mo, f.yy = g.yy;
        f.pin = (uint8_t)s.pin;
        f.antenna = !g.antenna[0] ? GLA_UNKNOWN : !strncmp(g.antenna, "OK", 2) ? GLA_OK : !strncmp(g.antenna, "OPEN", 4) ? GLA_OPEN : GLA_SHORT;
        f.have_alt = g.have_alt, f.have_speed = g.have_speed;
        f.baud = s.baud;
        f.lat = g.lat, f.lon = g.lon, f.alt = g.alt, f.speed_kmh = g.speed_kmh, f.course = g.course, f.hdop = g.hdop;
        f.good = g.good, f.bad = g.bad;
        link_send(GL_FIX, &f, sizeof f);
        GlStats st;
        make_stats(s, now, &st);
        link_send(GL_STATS, &st, sizeof st);
        static uint8_t m[GL_MAX_PAYLOAD];
        int k = 0;
        for (int y = 0; y < SYS_N; y++) {
            if (now - g.sys[y].at > 5000) continue;
            for (int i = 0; i < g.sys[y].n && k < GL_MAX_SATS; i++, k++) {
                const GpsSat &t = g.sys[y].sat[i];
                GlSat o = {(uint8_t)(t.sys | (gps_used(g, t.sys, t.prn, now) ? 0x80 : 0)), t.prn, t.elev, (uint8_t)(t.az / 2), t.snr};
                memcpy(m + 1 + k * 5, &o, 5);
            }
        }
        m[0] = (uint8_t)k;
        link_send(GL_SATS, m, 1 + k * 5);
    }
}

static void input_task(void *)
{
    for (;;) {
        kbd::poll();
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

// ---------------------------------------------------------------- the screen
static Surface s_scr(LCD_W, LCD_H, 27);
enum { V_FIX, V_COMPASS, V_MORE, V_RAW, V_COUNT };
static char s_note[40];   // a line for a moment (N, S)
static uint32_t s_note_until;
static int s_view;

static void header(Gfx &g, const char *right)
{
    g.text(10, 5, "GPS", &F::DejaVu12, col::TEXT);
    g.text(LCD_W - 10, 5, right, &F::DejaVu9, col::DIM, lgfx::top_right);
    g.hline(0, 21, LCD_W, col::LINE);
}

// every tracked satellite as a bar of its signal (0-50 dB), white when the fix uses it
static void bars(Gfx &g, const State &s, uint32_t now, int y0, int y1)
{
    GpsSat all[SYS_N * 32];
    int n = 0;
    for (int k = 0; k < SYS_N; k++) {
        const GpsSys &Y = s.gps.sys[k];
        if (now - Y.at > 5000) continue;
        for (int i = 0; i < Y.n && n < (int)(sizeof all / sizeof all[0]); i++) all[n++] = Y.sat[i];
    }
    if (!n) {
        g.text(LCD_W / 2, (y0 + y1) / 2, "no satellites reported yet", &F::DejaVu9, col::FAINT, lgfx::middle_center);
        return;
    }
    std::sort(all, all + n, [](const GpsSat &a, const GpsSat &b) { return a.snr > b.snr; });
    if (n > 28) n = 28;
    int x0 = 10, w = LCD_W - 20, slot = w / n, bw = std::min(slot - 2, 12), H = y1 - y0 - 10;
    for (int i = 0; i < n; i++) {
        const GpsSat &t = all[i];
        int x = x0 + i * slot + (slot - bw) / 2;
        int h = t.snr > 0 ? std::max(2, std::min(H, t.snr * H / 50)) : 1;
        uint16_t c = t.snr <= 0 ? col::LINE : gps_used(s.gps, t.sys, t.prn, now) ? col::TEXT : col::FAINT;
        g.fill(x, y1 - 10 - h, bw, h, c);
        char l[2] = {SYS_LETTER[t.sys], 0};
        if (slot >= 7) g.text(x + bw / 2, y1 - 8, l, &F::Font0, col::FAINT, lgfx::top_center);
    }
}

static void draw_looking(Gfx &g, const State &s)
{
    header(g, "looking for the module");
    g.text(LCD_W / 2, 40, "Listening for the GPS", &F::DejaVu18, col::TEXT, lgfx::middle_center);
    char b[64];
    snprintf(b, sizeof b, "G%d at %d baud", s.pin, s.baud);
    g.text(LCD_W / 2, 62, b, &F::DejaVu12, col::DIM, lgfx::middle_center);
    for (int k = 0; k < 2; k++) {
        if (!s.bytes[k]) snprintf(b, sizeof b, "G%d  silent", PINS[k]);
        else snprintf(b, sizeof b, "G%d  %u bytes, no NMEA yet", PINS[k], (unsigned)s.bytes[k]);
        g.text(LCD_W / 2, 84 + k * 14, b, &F::DejaVu9, s.bytes[k] ? col::DIM : col::FAINT, lgfx::middle_center);
    }
    g.text(LCD_W / 2, 124, "module TX to G1 or G2, VCC, GND", &F::DejaVu9, col::FAINT, lgfx::middle_center);
}

// text with a degree sign: '`' in t is drawn as a small ring
static void dtext(Gfx &g, int x, int y, const char *t, const IFont *f, uint16_t c)
{
    char part[64];
    for (;;) {
        const char *q = strchr(t, '`');
        int n = q ? (int)(q - t) : (int)strlen(t);
        n = std::min(n, (int)sizeof part - 1);
        memcpy(part, t, n);
        part[n] = 0;
        g.text(x, y, part, f, c);
        x += text_w(g.s, part, f);
        if (!q) return;
        g.s->setFont(f);
        int r = std::max(1, (int)g.s->fontHeight() / 9);   // the ring grows with the font
        g.s->drawCircle(x + r + 1, y - g.oy + r + 1, r, c);
        x += 2 * r + 3;
        t = q + 1;
    }
}

static void clock_line(char *t, int n, const Gps &p, const GlStats &st)
{
    if (!p.have_time) snprintf(t, n, "no time yet");
    else if (st.have_local) snprintf(t, n, "%02d:%02d:%02d local, %02d:%02d UTC", st.lhh, st.lmm, st.lss, p.hh, p.mm);
    else snprintf(t, n, "%02d:%02d:%02d UTC", p.hh, p.mm, p.ss);
}

static void draw_summary(Gfx &g, const State &s, const GlStats &st, uint32_t now)
{
    const Gps &p = s.gps;
    bool fix = has_fix(p, now);
    int inview, heard, best;
    sat_counts(p, now, &inview, &heard, &best);
    char b[80], t[40];
    clock_line(t, sizeof t, p, st);
    snprintf(b, sizeof b, "G%d  %d baud", s.pin, s.baud);
    header(g, b);
    if (fix) {
        snprintf(b, sizeof b, "%.6f %c", p.lat < 0 ? -p.lat : p.lat, p.lat < 0 ? 'S' : 'N');
        g.text(10, 28, b, &F::DejaVu18, col::TEXT);
        snprintf(b, sizeof b, "%.6f %c", p.lon < 0 ? -p.lon : p.lon, p.lon < 0 ? 'W' : 'E');
        g.text(10, 48, b, &F::DejaVu18, col::TEXT);
        if (p.have_alt) { snprintf(b, sizeof b, "%.0f m", p.alt); g.text(LCD_W - 10, 30, b, &F::DejaVu12, col::DIM, lgfx::top_right); }
        if (p.have_speed) { snprintf(b, sizeof b, "%.1f km/h", p.speed_kmh); g.text(LCD_W - 10, 50, b, &F::DejaVu12, col::DIM, lgfx::top_right); }
        snprintf(b, sizeof b, "%s fix   %d of %d sats   about %.0f m", p.fix_type == 2 ? "2D" : "3D", p.used, inview, st.acc_m);
        g.text(10, 72, b, &F::DejaVu9, col::DIM);
        snprintf(b, sizeof b, "%s%s%s", t, p.antenna[0] ? "   antenna " : "", p.antenna);
        g.text(10, 84, b, &F::DejaVu9, col::FAINT);
    } else {
        g.text(10, 28, "Working, no fix yet", &F::DejaVu18, col::TEXT);
        snprintf(b, sizeof b, "%d in view, %d heard, best %d dB", inview, heard, best);
        g.text(10, 52, b, &F::DejaVu12, col::DIM);
        snprintf(b, sizeof b, "%s%s%s", t, p.antenna[0] ? "   antenna " : "", p.antenna);
        g.text(10, 70, b, &F::DejaVu9, col::FAINT);
        g.text(10, 82, heard ? "keep it under open sky" : "take it outside, antenna up", &F::DejaVu9, col::FAINT);
    }
    bars(g, s, now, 96, LCD_H);
}

// the rest a fix gives: the time where you are, the sun, how far you've gone
static void draw_more(Gfx &g, const State &s, const GlStats &st, uint32_t now)
{
    const Gps &p = s.gps;
    header(g, "Tab: raw");
    char b[64];
    int y = 27;
    auto row = [&](const char *label, const char *value, bool lit) {
        g.text(10, y, label, &F::DejaVu9, col::FAINT);
        dtext(g, 62, y, value, &F::DejaVu9, lit ? col::TEXT : col::DIM);
        y += 13;
    };
    if (!p.have_time) snprintf(b, sizeof b, "waiting for the satellites' clock");
    else if (st.have_ldate) snprintf(b, sizeof b, "%02d:%02d:%02d  %s %d %s %d", st.lhh, st.lmm, st.lss, FUN_WDAY[st.lwday], st.ldd, FUN_MON[(st.lmo + 11) % 12], st.lyy);
    else snprintf(b, sizeof b, "%02d:%02d:%02d", st.lhh, st.lmm, st.lss);
    row(st.have_tz ? "Local" : "UTC", b, true);
    if (st.have_sun) {
        int e = (int)lroundf(st.sun_elev);
        if (e >= 0) snprintf(b, sizeof b, "%d` up in the %s", e, fun_compass(st.sun_az));
        else snprintf(b, sizeof b, "%d` below the horizon, %s", -e, fun_compass(st.sun_az));
        row("Sun", b, e >= 0);
        if (st.polar) snprintf(b, sizeof b, st.sun_elev > 0 ? "up all day today" : "down all day today");
        else snprintf(b, sizeof b, "rises %02d:%02d, sets %02d:%02d", st.rise_min / 60, st.rise_min % 60, st.set_min / 60, st.set_min % 60);
        row("", b, false);
    } else {
        row("Sun", "after the first fix", false);
        row("", "", false);
    }
    if (st.have_trip) {
        if (st.trip_m < 1000) snprintf(b, sizeof b, "%.0f m, top %.1f km/h", st.trip_m, st.top_kmh);
        else snprintf(b, sizeof b, "%.2f km, top %.1f km/h", st.trip_m / 1000, st.top_kmh);
        row("Trip", b, st.trip_m > 0);
        if (st.start_m < 1000) snprintf(b, sizeof b, "%.0f m %s of the start", st.start_m, fun_compass(st.start_bearing));
        else snprintf(b, sizeof b, "%.2f km %s of the start", st.start_m / 1000, fun_compass(st.start_bearing));
        row("Away", b, false);
    } else {
        row("Trip", "after the first fix", false);
        row("Away", "", false);
    }
    if (st.have_alt) snprintf(b, sizeof b, "%.0f m now, %.0f to %.0f m seen", p.alt, st.alt_lo, st.alt_hi);
    else snprintf(b, sizeof b, "needs a 3D fix");
    row("Height", b, false);
    snprintf(b, sizeof b, "%s", st.grid[0] ? st.grid : "-");
    if (st.have_ttff) snprintf(b + strlen(b), sizeof b - strlen(b), "    first fix %d s in", st.ttff_s);
    row("Grid", b, false);
    static const char *const NAME[SYS_N] = {"GPS", "BeiDou", "GLONASS", "Galileo"};
    b[0] = 0;
    for (int k = 0; k < SYS_N; k++)
        if (st.sys_view[k]) snprintf(b + strlen(b), sizeof b - strlen(b), "%s%s %d/%d", b[0] ? "  " : "", NAME[k], st.sys_used[k], st.sys_view[k]);
    row("Used", b[0] ? b : "no satellites yet", false);
    (void)now;
}

static void draw_raw(Gfx &g, const State &s)
{
    char b[64];
    snprintf(b, sizeof b, "raw   %u ok  %u bad", (unsigned)s.gps.good, (unsigned)s.gps.bad);
    header(g, b);
    int n = std::min(s.raw_n, RAW_N);
    for (int i = 0; i < n; i++) {
        const char *l = s.raw[(s.raw_n - n + i) % RAW_N];
        char t[41];
        strncpy(t, l, 40);
        t[40] = 0;
        g.text(0, 25 + i * 11, t, &F::Font0, i == n - 1 ? col::TEXT : col::DIM);
    }
    if (!n) g.text(LCD_W / 2, 78, "nothing yet", &F::DejaVu12, col::FAINT, lgfx::middle_center);
}

// the compass card, turned so the top of the deck's heading is up; the sun and the start on it
static void rose(Gfx &g, int cx, int cy, int r, const Compass &c, const GlStats &st)
{
    float h = c.have ? c.heading : 0;
    uint16_t tick = c.have ? col::DIM : col::LINE;
    for (int d = 0; d < 360; d += 15) {
        float a = (d - h) * (float)FUN_RAD, sn = sinf(a), cs = cosf(a);
        int r0 = d % 45 ? r - 4 : r - 8;
        g.line(cx + (int)lroundf(r0 * sn), cy - (int)lroundf(r0 * cs), cx + (int)lroundf(r * sn), cy - (int)lroundf(r * cs), d % 90 ? col::LINE : tick);
    }
    static const char *const L[4] = {"N", "E", "S", "W"};
    for (int k = 0; k < 4; k++) {
        float a = (k * 90 - h) * (float)FUN_RAD;
        g.text(cx + (int)lroundf((r - 17) * sinf(a)), cy - (int)lroundf((r - 17) * cosf(a)), L[k], &F::DejaVu9,
               !c.have ? col::LINE : k ? col::DIM : col::TEXT, lgfx::middle_center);
    }
    if (c.have && st.have_sun) {
        float a = (st.sun_az - h) * (float)FUN_RAD;
        g.circle(cx + (int)lroundf((r - 30) * sinf(a)), cy - (int)lroundf((r - 30) * cosf(a)), 3, st.sun_elev > 0 ? col::TEXT : col::FAINT);
    }
    if (c.have && st.have_start && st.start_m > 15) {
        float a = (st.start_bearing + 180 - h) * (float)FUN_RAD;
        int x = cx + (int)lroundf((r - 30) * sinf(a)), y = cy - (int)lroundf((r - 30) * cosf(a));
        g.fill(x - 2, y - 2, 5, 5, col::DIM);
    }
    g.tri(cx - 4, cy - r - 6, cx + 4, cy - r - 6, cx, cy - r + 1, col::TEXT);   // the top of the deck
}

static void draw_compass(Gfx &g, const State &s, const GlStats &st, uint32_t now)
{
    const Compass &c = s.cmp;
    header(g, imu::ok() ? "Tab: more" : "no gyro: GPS course only");
    rose(g, 56, 80, 44, c, st);
    char b[48];
    const int X = 116;
    if (c.have) {
        snprintf(b, sizeof b, "%d`", (int)lroundf(c.heading) % 360);
        dtext(g, X, 28, b, &F::DejaVu24, col::TEXT);
        g.text(LCD_W - 8, 34, fun_compass(c.heading), &F::DejaVu12, col::DIM, lgfx::top_right);
        uint32_t age = (now - c.set_at) / 1000;
        if (c.moving_gps) snprintf(b, sizeof b, "GPS course, moving");
        else if (age < 60) snprintf(b, sizeof b, "from %s %us ago", HS_NAME[c.src], (unsigned)age);
        else snprintf(b, sizeof b, "from %s %um ago", HS_NAME[c.src], (unsigned)(age / 60));
        g.text(X, 58, b, &F::DejaVu9, col::DIM);
        snprintf(b, sizeof b, "good to about %d`", cmp_error(c, now));
        dtext(g, X, 70, b, &F::DejaVu9, col::FAINT);
        if (st.have_sun) { snprintf(b, sizeof b, "sun %s%s", cmp_rel(st.sun_az, c.heading), st.sun_elev > 0 ? "" : " (down)"); g.text(X, 86, b, &F::DejaVu9, col::DIM); }
        if (st.have_start && st.start_m > 15) {
            if (st.start_m < 1000) snprintf(b, sizeof b, "start %.0f m %s", st.start_m, cmp_rel(st.start_bearing + 180, c.heading));
            else snprintf(b, sizeof b, "start %.1f km %s", st.start_m / 1000, cmp_rel(st.start_bearing + 180, c.heading));
            g.text(X, 98, b, &F::DejaVu9, col::DIM);
        }
    } else {
        g.text(X, 28, "---", &F::DejaVu24, col::FAINT);
        g.text(X, 58, "no north yet: walk a few", &F::DejaVu9, col::DIM);
        g.text(X, 70, "steps, deck facing ahead", &F::DejaVu9, col::DIM);
    }
    if (now < s_note_until) g.text(X, 116, s_note, &F::DejaVu9, col::TEXT);
    else g.text(X, 116, "N facing north  S sun", &F::DejaVu9, col::FAINT);
}

static void draw(Gfx &g, const State &s, const GlStats &st, uint32_t now)
{
    if (s_view == V_COMPASS) { draw_compass(g, s, st, now); return; }
    if (s_view == V_RAW) draw_raw(g, s);
    else if (!s.locked) draw_looking(g, s);
    else if (s_view == V_MORE) draw_more(g, s, st, now);
    else draw_summary(g, s, st, now);
}

extern "C" void app_main(void)
{
    tdk_return_start();   // from TinyDeck Home: hold G0 for 2 s to go back
    s_mux = xSemaphoreCreateMutex();
    esp_err_t e = nvs_flash_init();
    if (e == ESP_OK) read_tz();
    hw::init();
    lcd::init();
    lcd::brightness(85);
    kbd::init();
    imu::init();
    s_scr.begin(&lcd::dev());
    xTaskCreate(input_task, "input", 3072, nullptr, 5, nullptr);
    xTaskCreate(gps_task, "gps", 6144, nullptr, 6, nullptr);
    link_start();
    xTaskCreate(imu_task, "imu", 3072, nullptr, 5, nullptr);
    xTaskCreate(link_task, "link", 4096, nullptr, 4, nullptr);
    static State snap;
    uint32_t last = 0;
    for (;;) {
        kbd::Event e;
        if (kbd::next_event(&e, 50) && !e.repeat) {
            if (e.key == kbd::K_TAB) s_view = (s_view + 1) % V_COUNT;
            else if (e.key == kbd::K_R) s_rescan = true;
            else if (e.key == kbd::K_N || e.key == kbd::K_S) {
                uint32_t t = hw::millis();
                xSemaphoreTake(s_mux, portMAX_DELAY);
                static GlStats st;
                make_stats(S, t, &st);
                if (e.key == kbd::K_N) { cmp_set(S.cmp, 0, HS_NORTH, t); snprintf(s_note, sizeof s_note, "north set"); }
                else if (st.have_sun && st.sun_elev > 0) { cmp_set(S.cmp, st.sun_az, HS_SUN, t); snprintf(s_note, sizeof s_note, "set by the sun"); }
                else snprintf(s_note, sizeof s_note, st.have_sun ? "the sun is down" : "the sun needs a fix");
                xSemaphoreGive(s_mux);
                s_note_until = t + 2500;
                s_view = V_COMPASS;
            }
            last = 0;
        }
        uint32_t now = hw::millis();
        if (now - last < (s_view == V_COMPASS ? 50u : 200u)) continue;
        last = now;
        xSemaphoreTake(s_mux, portMAX_DELAY);
        snap = S;
        xSemaphoreGive(s_mux);
        static GlStats st;
        make_stats(snap, now, &st);
        s_scr.render([&](Gfx &g) { draw(g, snap, st, now); }, 0, LCD_H, false, lcd::lock, lcd::unlock);
    }
}
