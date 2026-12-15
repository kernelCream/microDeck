// TinyDeck Sky, the Cardputer: where and when, the view, the keys, and everything about what you
// picked. Astronomy Engine (MIT, Don Cross) works out the sky; the CYD draws it.
// A GPS module on the Grove port (its TX on G1 or G2, any usual baud: found by listening) gives the place
// and sets the clock. The CYD-S3 holds the view while a finger moves it (SK_LOOK) and asks for the rest
// with SK_CMD; it gets the time and place (SK_STATUS) and what's picked (SK_INFO) for its own screen.
//
//   core 1   the view: keys, 30 view packets a second to the CYD, this screen
//   core 0   the link, and the slow astronomy (rise/set searches, tonight's summary)
//
// Keys:  ; . , /  look around (Fn: faster)    - =  zoom out / in      Enter  centre on what's picked (and follow)
//        Tab  next planet   S  search   P  place   Space  pause time   [ ]  time slower / faster
//        H J  -/+ one hour   D F  -/+ one day   R  now   I  info / tonight   Q  all the keys
//        C lines  V names of constellations  N star names  M Milky Way  G grid  E ecliptic
//        A atmosphere  B ground  O deep sky  Z night (red)   Fn [ ]  brightness   G0 held 2 s: Home
//        L  here: the GPS fix, what's straight overhead, how dark it is   (on the place page) G  the GPS's place
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "board.h"
#include "gfx.h"
#include "cities.h"
#include "sky.h"
#include "sky_astro.h"
#include "sky_data.h"
#include "tdk_return.h"
#include "nmea.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_timer.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <sys/time.h>

using namespace kbd;
static const char *TAG = "sky";
static const uart_port_t PORT = UART_NUM_1;

// ---------------------------------------------------------------- settings
static struct Settings {
    uint32_t version;
    float lat, lon;
    char place[24];
    uint16_t flags;
    uint8_t bright, placed;
    float az, alt, fov;
} SET = {2, 51.51f, -0.13f, "London", VF_LINES | VF_NAMES | VF_MILKY | VF_ATMOS | VF_GROUND | VF_DSO | VF_CONNAMES, 80, 0, 180, 30, 100};

static void settings_load()
{
    nvs_handle_t h;
    if (nvs_open("sky", NVS_READONLY, &h) != ESP_OK) return;
    Settings t;
    size_t n = sizeof t;
    if (nvs_get_blob(h, "set", &t, &n) == ESP_OK && n == sizeof t && t.version == SET.version) SET = t;
    nvs_close(h);
}
static void settings_save()
{
    nvs_handle_t h;
    if (nvs_open("sky", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "set", &SET, sizeof SET);
    nvs_commit(h);
    nvs_close(h);
}
// TinyDeck Home's time zone: its "tdhome"/"prefs" blob (minutes east of UTC at byte 12, DST at 14)
static int tz_minutes()
{
    nvs_handle_t h;
    int tz = 0;
    if (nvs_open("tdhome", NVS_READONLY, &h) != ESP_OK) return 0;
    uint8_t b[20];
    size_t n = sizeof b;
    if (nvs_get_blob(h, "prefs", b, &n) == ESP_OK && n == 20) tz = (int16_t)(b[12] | b[13] << 8) + (b[14] ? 60 : 0);
    nvs_close(h);
    return tz;
}
static int s_tz;

// ---------------------------------------------------------------- time
// the shown moment runs from a base at a rate (1 = real time, 0 = paused)
static double s_base_sim, s_base_real, s_rate = 1;
static bool s_clock_ok;
static double real_now()
{
    struct timeval tv;
    gettimeofday(&tv, nullptr);
    return tv.tv_sec + tv.tv_usec * 1e-6;
}
static double sim_now() { return s_base_sim + (real_now() - s_base_real) * s_rate; }
static void set_rate(double r) { s_base_sim = sim_now(); s_base_real = real_now(); s_rate = r; }
static void jump(double secs) { s_base_sim = sim_now() + secs; s_base_real = real_now(); }
static void to_now()
{
    s_base_real = real_now();
    s_base_sim = s_clock_ok ? s_base_real : 1798833600.0;   // no clock: 2027-01-01 00:00 UTC
    s_rate = 1;
}
static const double RATES[] = {-86400, -3600, -600, -60, -10, -1, 0, 1, 10, 60, 600, 3600, 86400};

static void fmt_time(double unix_s, char *out, int n, bool date)
{
    time_t t = (time_t)floor(unix_s + s_tz * 60);
    struct tm tm;
    gmtime_r(&t, &tm);
    static const char *const D[7] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *const M[12] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    if (date) snprintf(out, n, "%s %d %s %d", D[tm.tm_wday], tm.tm_mday, M[tm.tm_mon], tm.tm_year + 1900);
    else snprintf(out, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
}
static double unix_of(astro_time_t t) { return t.ut * 86400.0 + 946728000.0; }

// ---------------------------------------------------------------- the GPS (Grove port, receive only)
static const uart_port_t GPS_UART = UART_NUM_2;
static const int GPS_PINS[2] = {1, 2};
static const int GPS_BAUDS[] = {9600, 115200, 38400, 57600, 19200, 4800};
static portMUX_TYPE s_gps_mux = portMUX_INITIALIZER_UNLOCKED;
static struct {
    int state;            // SKG_*
    int sats, inview, fix_type;
    bool fix, have_alt, have_time;
    double lat, lon;      // the place in use (moves on a change of 0.01 deg)
    double flat, flon;    // the fix now
    float alt, hdop;
    int hh, mm, ss;       // UTC
    uint32_t fix_at;
    bool clock_from_gps;
} s_gps;
static bool s_gps_follow = true;    // the place follows the GPS (until a place is picked by hand)
static volatile bool s_gps_moved;   // a new GPS place, for the main task
static volatile bool s_bodies_stale, s_info_stale;

static int64_t days_from_civil(int y, int m, int d)
{
    y -= m <= 2;
    int era = (y >= 0 ? y : y - 399) / 400, yoe = y - era * 400;
    int doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1, doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (int64_t)era * 146097 + doe - 719468;
}

static void gps_task(void *)
{
    uart_config_t c = {};
    c.baud_rate = GPS_BAUDS[0];
    c.data_bits = UART_DATA_8_BITS;
    c.parity = UART_PARITY_DISABLE;
    c.stop_bits = UART_STOP_BITS_1;
    c.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    c.source_clk = UART_SCLK_DEFAULT;
    if (uart_driver_install(GPS_UART, 2048, 0, 0, nullptr, 0) != ESP_OK) vTaskDelete(nullptr);
    uart_param_config(GPS_UART, &c);
    const int NC = 2 * (int)(sizeof GPS_BAUDS / sizeof GPS_BAUDS[0]);
    int cand = -1, good = 0;
    bool locked = false;
    uint32_t t0 = 0, last_ok = 0, clock_at = 0;
    static Gps g;
    static NmeaLine L;
    static uint8_t buf[256];
    char line[100];
    for (;;) {
        uint32_t now = hw::millis();
        if (cand < 0 || (!locked && now - t0 > 1600) || (locked && now - last_ok > 4000)) {
            // the next pin and baud (or this one again, when it went quiet)
            if (!(locked && cand >= 0)) cand = (cand + 1) % NC;
            locked = false;
            good = 0;
            t0 = now;
            L.in = false;
            int pin = GPS_PINS[cand % 2];
            uart_set_baudrate(GPS_UART, GPS_BAUDS[cand / 2]);
            uart_set_pin(GPS_UART, UART_PIN_NO_CHANGE, pin, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
            gpio_set_pull_mode((gpio_num_t)pin, GPIO_PULLUP_ONLY);
            uart_flush_input(GPS_UART);
            portENTER_CRITICAL(&s_gps_mux);
            s_gps.state = SKG_NONE;
            s_gps.fix = false;
            portEXIT_CRITICAL(&s_gps_mux);
        }
        int n = uart_read_bytes(GPS_UART, buf, sizeof buf, pdMS_TO_TICKS(50));
        now = hw::millis();
        bool rmc = false;
        for (int i = 0; i < n; i++) {
            if (nmea_feed(L, (char)buf[i], line, sizeof line) != 1) continue;
            nmea_parse(g, line, now);
            good++;
            last_ok = now;
            if (strstr(line, "RMC")) rmc = true;
        }
        if (!locked && good >= 2) { locked = true; ESP_LOGI(TAG, "GPS on G%d at %d baud", GPS_PINS[cand % 2], GPS_BAUDS[cand / 2]); }
        if (!locked) continue;
        bool fix = now - g.fix_at < 3000 && (g.quality > 0 || g.rmc_valid) && g.have_pos;
        portENTER_CRITICAL(&s_gps_mux);
        s_gps.state = fix ? SKG_FIX : SKG_NOFIX;
        s_gps.sats = g.used;
        s_gps.fix_type = g.fix_type;
        s_gps.inview = 0;
        for (int k = 0; k < SYS_N; k++) if (now - g.sys[k].at < 5000) s_gps.inview += g.sys[k].n;
        s_gps.flat = g.lat, s_gps.flon = g.lon;
        s_gps.have_alt = g.have_alt && fix, s_gps.alt = g.alt, s_gps.hdop = g.hdop;
        s_gps.have_time = g.have_time, s_gps.hh = g.hh, s_gps.mm = g.mm, s_gps.ss = g.ss;
        bool moved = fix && (!s_gps.fix || fabs(g.lat - s_gps.lat) > 0.01 || fabs(g.lon - s_gps.lon) > 0.01);
        s_gps.fix = fix;
        if (moved) s_gps.lat = g.lat, s_gps.lon = g.lon, s_gps.fix_at = now;
        portEXIT_CRITICAL(&s_gps_mux);
        if (moved) s_gps_moved = true;
        // the satellites' clock: set ours from it (once a minute at most, when it's off by 2 s or more)
        if (rmc && g.rmc_valid && g.have_date && g.have_time && (!s_clock_ok || now - clock_at > 60000)) {
            double gps = (double)days_from_civil(2000 + g.yy, g.mo, g.dd) * 86400 + g.hh * 3600 + g.mm * 60 + g.ss;
            if (!s_clock_ok || fabs(gps - real_now()) >= 2) {
                bool first = !s_clock_ok;
                struct timeval tv = {(time_t)gps, 0};
                settimeofday(&tv, nullptr);
                s_clock_ok = true;
                s_gps.clock_from_gps = true;
                if (first) to_now();
                s_bodies_stale = true;
                s_info_stale = true;
                ESP_LOGI(TAG, "clock set from the GPS");
            }
            clock_at = now;
        }
    }
}

// ---------------------------------------------------------------- the link
static SemaphoreHandle_t s_tx;
static void send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[SK_MAXPAY + 8];
    xSemaphoreTake(s_tx, portMAX_DELAY);
    int len = sk_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
    xSemaphoreGive(s_tx);
}
struct Touch { uint8_t state; int16_t x, y; };
static QueueHandle_t s_touch, s_pick, s_look, s_cmd;
struct Pick { uint8_t kind; uint16_t id; };
struct Cmd { uint8_t cmd, arg; uint16_t id; };
static volatile bool s_send_info = true;
static volatile uint32_t s_cyd_heard;
static volatile int s_cyd_fps, s_cyd_ms[2];

static void rx_task(void *)
{
    sk_parser_t ps = {};
    uint8_t rx[64];
    for (;;) {
        int n = uart_read_bytes(PORT, rx, 1, pdMS_TO_TICKS(30));
        if (n > 0) {
            size_t more = 0;
            uart_get_buffered_data_len(PORT, &more);
            if (more) n += uart_read_bytes(PORT, rx + 1, more < sizeof rx - 1 ? more : sizeof rx - 1, 0);
        }
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!sk_feed(&ps, rx[i], &type, &p, &len)) continue;
            s_cyd_heard = hw::millis();
            if (type == SK_TOUCH && len >= 5) { Touch t = {p[0], (int16_t)(p[1] | p[2] << 8), (int16_t)(p[3] | p[4] << 8)}; xQueueSend(s_touch, &t, 0); }
            else if (type == SK_PICK && len >= 3) { Pick k = {p[0], (uint16_t)(p[1] | p[2] << 8)}; xQueueSend(s_pick, &k, 0); }
            else if (type == SK_FPS && len >= 3) { s_cyd_fps = p[0]; s_cyd_ms[0] = p[1]; s_cyd_ms[1] = p[2]; }
            else if (type == SK_ZOOM && len >= 2) { Touch t = {3, (int16_t)(p[0] | p[1] << 8), 0}; xQueueSend(s_touch, &t, 0); }
            else if (type == SK_LOOK && len >= (int)sizeof(sk_look_t)) { sk_look_t l; memcpy(&l, p, sizeof l); xQueueOverwrite(s_look, &l); }
            else if (type == SK_CMD && len >= 4) { Cmd c = {p[0], p[1], (uint16_t)(p[2] | p[3] << 8)}; xQueueSend(s_cmd, &c, 0); }
            else if (type == SK_REQ) { uint8_t b = (uint8_t)(SET.bright * 255 / 100); send(SK_BRIGHT, &b, 1); s_send_info = true; }
        }
    }
}

static void link_start()
{
    s_tx = xSemaphoreCreateMutex();
    s_touch = xQueueCreate(16, sizeof(Touch));
    s_pick = xQueueCreate(4, sizeof(Pick));
    s_look = xQueueCreate(1, sizeof(sk_look_t));
    s_cmd = xQueueCreate(8, sizeof(Cmd));
    uart_config_t cfg = {};
    uint8_t kind = 0;   // the CYD TinyDeck Home saw up there: a CYD-S3 (2) takes the link at 5 Mbaud
    nvs_handle_t h;
    if (nvs_open("tdk", NVS_READONLY, &h) == ESP_OK) { nvs_get_u8(h, "cydkind", &kind); nvs_close(h); }
    cfg.baud_rate = kind == 2 ? SK_BAUD_S3 : SK_BAUD;
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(PORT, 1024, 4096, 0, nullptr, 0);
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    xTaskCreatePinnedToCore(rx_task, "skrx", 4096, nullptr, 11, nullptr, 0);
}

// ---------------------------------------------------------------- the astronomy worker
static SemaphoreHandle_t s_astro;      // Astronomy Engine is used by one task at a time
static SemaphoreHandle_t s_info_mux;
static volatile bool s_info_dirty = true;
static uint8_t s_sel_kind = SK_NONE;
static uint16_t s_sel_id;
static const char *const BODY_NAME[SB_COUNT] = {"Sun", "Moon", "Mercury", "Venus", "Mars", "Jupiter", "Saturn", "Uranus", "Neptune"};
static const astro_body_t ABODY[SB_COUNT] = {BODY_SUN, BODY_MOON, BODY_MERCURY, BODY_VENUS, BODY_MARS, BODY_JUPITER, BODY_SATURN, BODY_URANUS, BODY_NEPTUNE};

struct Info {
    char title[40], sub[48], line[6][48];
    int nlines;
    bool tonight;
};
static Info s_info;
static volatile uint32_t s_info_ver;

static void line_rs(Info &I, astro_body_t b, astro_observer_t obs, astro_time_t t)
{
    // the next rise, highest point and set from a little before now
    astro_time_t t0 = Astronomy_AddDays(t, -0.5);
    astro_search_result_t r = Astronomy_SearchRiseSet(b, obs, DIRECTION_RISE, t0, 1.5);
    astro_search_result_t s = Astronomy_SearchRiseSet(b, obs, DIRECTION_SET, r.status == ASTRO_SUCCESS ? r.time : t0, 1.5);
    astro_hour_angle_t tr = Astronomy_SearchHourAngleEx(b, obs, 0, r.status == ASTRO_SUCCESS ? r.time : t0, +1);
    char a[12], bb[12], c[12];
    if (r.status == ASTRO_SUCCESS) fmt_time(unix_of(r.time), a, sizeof a, false); else snprintf(a, sizeof a, "--");
    if (tr.status == ASTRO_SUCCESS) fmt_time(unix_of(tr.time), bb, sizeof bb, false); else snprintf(bb, sizeof bb, "--");
    if (s.status == ASTRO_SUCCESS) fmt_time(unix_of(s.time), c, sizeof c, false); else snprintf(c, sizeof c, "--");
    if (r.status != ASTRO_SUCCESS && s.status != ASTRO_SUCCESS) {
        astro_equatorial_t e = Astronomy_Equator(b, &t, obs, EQUATOR_OF_DATE, ABERRATION);
        astro_horizon_t h = Astronomy_Horizon(&t, obs, e.ra, e.dec, REFRACTION_NORMAL);
        snprintf(I.line[I.nlines++], 48, h.altitude > 0 ? "Never sets here" : "Never rises here");
        return;
    }
    snprintf(I.line[I.nlines++], 48, "Rise %s   High %s   Set %s", a, bb, c);
}

static void moon_phase_name(double ang, char *out, int n)
{
    static const char *const P[8] = {"New Moon", "Waxing crescent", "First quarter", "Waxing gibbous", "Full Moon", "Waning gibbous", "Last quarter", "Waning crescent"};
    snprintf(out, n, "%s", P[(int)((ang + 22.5) / 45) % 8]);
}

static void compute_info(double unix_s, uint8_t kind, uint16_t id)
{
    Info I = {};
    astro_time_t t = sky_time_from_unix(unix_s);
    astro_observer_t obs = Astronomy_MakeObserver(SET.lat, SET.lon, 0);
    auto altaz = [&](astro_body_t b) {
        astro_equatorial_t e = Astronomy_Equator(b, &t, obs, EQUATOR_OF_DATE, ABERRATION);
        astro_horizon_t h = Astronomy_Horizon(&t, obs, e.ra, e.dec, REFRACTION_NORMAL);
        static const char *const C[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
        snprintf(I.line[I.nlines++], 48, "Alt %+.1f\x7f   Az %.1f\x7f (%s)", h.altitude, h.azimuth, C[(int)((h.azimuth + 22.5) / 45) % 8]);
        return e;
    };
    if (kind == SK_PLANET && id < SB_COUNT) {
        astro_body_t b = ABODY[id];
        snprintf(I.title, sizeof I.title, "%s", BODY_NAME[id]);
        astro_equatorial_t e = altaz(b);
        astro_equatorial_t ej = Astronomy_Equator(b, &t, obs, EQUATOR_J2000, ABERRATION);
        astro_constellation_t con = Astronomy_Constellation(ej.ra, ej.dec);
        if (id == SB_SUN) {
            snprintf(I.sub, sizeof I.sub, "Our star, in %s", con.status == ASTRO_SUCCESS ? con.name : "?");
            line_rs(I, b, obs, t);
            astro_search_result_t dk = Astronomy_SearchAltitude(BODY_SUN, obs, DIRECTION_SET, t, 1, -18);
            char a[12];
            if (dk.status == ASTRO_SUCCESS) { fmt_time(unix_of(dk.time), a, sizeof a, false); snprintf(I.line[I.nlines++], 48, "Full darkness from %s", a); }
            snprintf(I.line[I.nlines++], 48, "Distance %.4f AU", e.dist);
        } else if (id == SB_MOON) {
            astro_angle_result_t ph = Astronomy_MoonPhase(t);
            astro_illum_t il = Astronomy_Illumination(BODY_MOON, t);
            char pn[24];
            moon_phase_name(ph.angle, pn, sizeof pn);
            snprintf(I.sub, sizeof I.sub, "%s, %d%% lit, in %s", pn, (int)(il.phase_fraction * 100 + 0.5), con.status == ASTRO_SUCCESS ? con.name : "?");
            line_rs(I, b, obs, t);
            snprintf(I.line[I.nlines++], 48, "Distance %.0f km", e.dist * 149597870.7);
            astro_moon_quarter_t q = Astronomy_SearchMoonQuarter(t);
            for (int k = 0; k < 4 && q.status == ASTRO_SUCCESS && q.quarter != 2; k++) q = Astronomy_NextMoonQuarter(q);
            char d[24];
            if (q.status == ASTRO_SUCCESS) { fmt_time(unix_of(q.time), d, sizeof d, true); snprintf(I.line[I.nlines++], 48, "Next full Moon %s", d); }
        } else {
            astro_illum_t il = Astronomy_Illumination(b, t);
            snprintf(I.sub, sizeof I.sub, "Planet, magnitude %.1f, in %s", il.mag, con.status == ASTRO_SUCCESS ? con.name : "?");
            line_rs(I, b, obs, t);
            double lm = e.dist * 149597870.7 / 299792.458 / 60;
            snprintf(I.line[I.nlines++], 48, "%.2f AU away (light: %.0f min)", e.dist, lm);
            static const double D[SB_COUNT] = {1392700, 3474.8, 4879, 12104, 6779, 139820, 116460, 50724, 49244};
            snprintf(I.line[I.nlines++], 48, "Disc %.1f\"   %d%% lit", 2 * atan(D[id] / 2 / (e.dist * 149597870.7)) * 206264.8, (int)(il.phase_fraction * 100 + 0.5));
        }
    } else if (kind == SK_STAR && id < SKY_NSTARS) {
        const SkyStar &s = SKY_STARS[id];
        const SkyName *nm = nullptr;
        for (int i = 0; i < SKY_NNAMES; i++) if (SKY_NAMES[i].star == id) { nm = &SKY_NAMES[i]; break; }
        double ra = s.ra * (24.0 / 65536), dec = s.dec * (90.0 / 16384);
        astro_constellation_t con = Astronomy_Constellation(ra, dec);
        const char *gen = "";
        for (int i = 0; i < SKY_NCONS; i++) if (con.status == ASTRO_SUCCESS && !strcmp(SKY_CONS[i].ab, con.symbol)) gen = SKY_CONS[i].gen;
        if (nm && nm->name[0]) snprintf(I.title, sizeof I.title, "%s", nm->name);
        else if (nm && nm->bayer[0]) snprintf(I.title, sizeof I.title, "%s %s", nm->bayer, gen);
        else snprintf(I.title, sizeof I.title, "HIP %u", s.hip);
        static const char *const COL[] = {"blue-white", "white", "yellow-white", "yellow", "orange", "red"};
        float bv = s.bv / 50.0f;
        int ci = bv < 0 ? 0 : bv < 0.3f ? 1 : bv < 0.58f ? 2 : bv < 0.8f ? 3 : bv < 1.4f ? 4 : 5;
        snprintf(I.sub, sizeof I.sub, "%s%s%sStar, mag %.1f, %s", nm && nm->name[0] && nm->bayer[0] ? nm->bayer : "", nm && nm->name[0] && nm->bayer[0] ? " " : "",
                 nm && nm->name[0] && nm->bayer[0] ? gen : "", s.mag10 / 10.0, COL[ci]);
        if (nm && nm->name[0] && nm->bayer[0]) {   // put the designation on its own
            snprintf(I.sub, sizeof I.sub, "%s %s  -  mag %.1f, %s", nm->bayer, gen, s.mag10 / 10.0, COL[ci]);
        }
        Astronomy_DefineStar(BODY_STAR1, ra, dec, 1000);
        altaz(BODY_STAR1);
        line_rs(I, BODY_STAR1, obs, t);
        snprintf(I.line[I.nlines++], 48, "RA %02dh%02dm  Dec %+.1f\x7f   in %s", (int)ra, (int)(fmod(ra, 1) * 60), dec, con.status == ASTRO_SUCCESS ? con.name : "?");
        if (s.hip) snprintf(I.line[I.nlines++], 48, "Hipparcos %u", s.hip);
    } else if (kind == SK_DSO && id < SKY_NMESSIER) {
        const SkyDso &d = SKY_DSO[id];
        snprintf(I.title, sizeof I.title, "%s%s%s", d.id, d.name[0] ? "  " : "", d.name);
        double ra = d.ra * (24.0 / 65536), dec = d.dec * (90.0 / 16384);
        astro_constellation_t con = Astronomy_Constellation(ra, dec);
        snprintf(I.sub, sizeof I.sub, "%s in %s", d.type, con.status == ASTRO_SUCCESS ? con.name : "?");
        Astronomy_DefineStar(BODY_STAR2, ra, dec, 1000);
        altaz(BODY_STAR2);
        line_rs(I, BODY_STAR2, obs, t);
        snprintf(I.line[I.nlines++], 48, "Mag %.1f   size %d'   %s", d.mag10 / 10.0, d.size_am, d.ngc);
    } else if (kind == SK_CON && id < SKY_NCONS) {
        const SkyCon &c = SKY_CONS[id];
        snprintf(I.title, sizeof I.title, "%s", c.name);
        snprintf(I.sub, sizeof I.sub, "Constellation (%s, %s)", c.ab, c.gen);
        Astronomy_DefineStar(BODY_STAR1, c.ra * (24.0 / 65536), c.dec * (90.0 / 16384), 1000);
        altaz(BODY_STAR1);
        line_rs(I, BODY_STAR1, obs, t);
    } else {
        // tonight
        I.tonight = true;
        snprintf(I.title, sizeof I.title, "Tonight");
        char a[12], b2[12], c[12];
        astro_time_t noon = Astronomy_AddDays(t, -0.25);
        astro_search_result_t ss = Astronomy_SearchRiseSet(BODY_SUN, obs, DIRECTION_SET, noon, 1);
        astro_search_result_t dk = Astronomy_SearchAltitude(BODY_SUN, obs, DIRECTION_SET, ss.status == ASTRO_SUCCESS ? ss.time : noon, 1, -18);
        astro_search_result_t sr = Astronomy_SearchRiseSet(BODY_SUN, obs, DIRECTION_RISE, ss.status == ASTRO_SUCCESS ? ss.time : noon, 1);
        if (ss.status == ASTRO_SUCCESS) fmt_time(unix_of(ss.time), a, sizeof a, false); else snprintf(a, sizeof a, "--");
        if (dk.status == ASTRO_SUCCESS) fmt_time(unix_of(dk.time), b2, sizeof b2, false); else snprintf(b2, sizeof b2, "never");
        if (sr.status == ASTRO_SUCCESS) fmt_time(unix_of(sr.time), c, sizeof c, false); else snprintf(c, sizeof c, "--");
        snprintf(I.sub, sizeof I.sub, "Sunset %s   dark %s   sunrise %s", a, b2, c);
        astro_angle_result_t ph = Astronomy_MoonPhase(t);
        astro_illum_t il = Astronomy_Illumination(BODY_MOON, t);
        char pn[24];
        moon_phase_name(ph.angle, pn, sizeof pn);
        astro_search_result_t mr = Astronomy_SearchRiseSet(BODY_MOON, obs, DIRECTION_RISE, noon, 1);
        astro_search_result_t ms = Astronomy_SearchRiseSet(BODY_MOON, obs, DIRECTION_SET, noon, 1);
        if (mr.status == ASTRO_SUCCESS) fmt_time(unix_of(mr.time), a, sizeof a, false); else snprintf(a, sizeof a, "--");
        if (ms.status == ASTRO_SUCCESS) fmt_time(unix_of(ms.time), c, sizeof c, false); else snprintf(c, sizeof c, "--");
        snprintf(I.line[I.nlines++], 48, "Moon: %s, %d%% (rise %s, set %s)", pn, (int)(il.phase_fraction * 100 + 0.5), a, c);
        // planets worth looking for: above the horizon an hour after dark
        astro_time_t look = dk.status == ASTRO_SUCCESS ? Astronomy_AddDays(dk.time, 1 / 24.0) : (ss.status == ASTRO_SUCCESS ? Astronomy_AddDays(ss.time, 0.06) : t);
        char pl[48] = "Up after dark:";
        int n = 0;
        for (int k = SB_MERCURY; k < SB_COUNT; k++) {
            astro_equatorial_t e = Astronomy_Equator(ABODY[k], &look, obs, EQUATOR_OF_DATE, ABERRATION);
            astro_horizon_t h = Astronomy_Horizon(&look, obs, e.ra, e.dec, REFRACTION_NORMAL);
            astro_illum_t ik = Astronomy_Illumination(ABODY[k], look);
            if (h.altitude > 5 && ik.mag < 6.5 && strlen(pl) < 38) { strcat(pl, " "); strcat(pl, BODY_NAME[k]); n++; }
        }
        if (!n) strcat(pl, " no bright planets");
        snprintf(I.line[I.nlines++], 48, "%s", pl);
        snprintf(I.line[I.nlines++], 48, "S search  Tab planets  tap the sky");
    }
    xSemaphoreTake(s_info_mux, portMAX_DELAY);
    s_info = I;
    s_info_ver = s_info_ver + 1;
    xSemaphoreGive(s_info_mux);
}

static void astro_task(void *)
{
    double last = 0;
    for (;;) {
        double now = sim_now();
        if (s_info_dirty || fabs(now - last) > 60) {
            s_info_dirty = false;
            last = now;
            xSemaphoreTake(s_astro, portMAX_DELAY);
            compute_info(now, s_sel_kind, s_sel_id);
            xSemaphoreGive(s_astro);
        }
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

// ---------------------------------------------------------------- search
struct Hit { uint8_t kind; uint16_t id; char label[32]; };
static Hit s_hits[6];
static int s_nhits, s_hit_sel;
static char s_query[24];

static bool imatch(const char *hay, const char *q)
{
    int n = strlen(q);
    if (!n) return false;
    for (const char *h = hay; *h; h++) {
        int k = 0;
        while (k < n && h[k] && ((h[k] | 32) == (q[k] | 32))) k++;
        if (k == n) return true;
    }
    return false;
}
static void search()
{
    s_nhits = 0;
    s_hit_sel = 0;
    auto add = [&](uint8_t kind, uint16_t id, const char *label) {
        if (s_nhits >= 6) return;
        Hit &h = s_hits[s_nhits++];
        h.kind = kind; h.id = id;
        snprintf(h.label, sizeof h.label, "%s", label);
    };
    for (int i = 0; i < SB_COUNT; i++) if (imatch(BODY_NAME[i], s_query)) add(SK_PLANET, i, BODY_NAME[i]);
    for (int i = 0; i < SKY_NNAMES && s_nhits < 6; i++) if (SKY_NAMES[i].name[0] && imatch(SKY_NAMES[i].name, s_query)) add(SK_STAR, SKY_NAMES[i].star, SKY_NAMES[i].name);
    for (int i = 0; i < SKY_NCONS && s_nhits < 6; i++) if (imatch(SKY_CONS[i].name, s_query) || !strcasecmp(SKY_CONS[i].ab, s_query)) add(SK_CON, i, SKY_CONS[i].name);
    for (int i = 0; i < SKY_NMESSIER && s_nhits < 6; i++) {
        char b[40];
        snprintf(b, sizeof b, "%s %s", SKY_DSO[i].id, SKY_DSO[i].name);
        if (imatch(b, s_query)) add(SK_DSO, i, b);
    }
}

// ---------------------------------------------------------------- the view
static sk_view_t V;
static double s_bodies_at = -1e18;
enum Page { PG_INFO, PG_SEARCH, PG_PLACE, PG_KEYS, PG_COORDS, PG_TIME, PG_HERE };
// what's above this place (worked out once a second, for the L page)
static struct Here {
    char con[32];     // the constellation straight overhead
    double lst;       // local sidereal time, hours
} s_here;
static Page s_page = PG_INFO;
static int s_city_sel;
static char s_coord_text[32], s_time_text[24];
static char s_toast[40];
static uint32_t s_toast_until;
static void toast(const char *t) { snprintf(s_toast, sizeof s_toast, "%s", t); s_toast_until = hw::millis() + 1600; }

static bool sel_position(float *az, float *alt)
{
    if (s_sel_kind == SK_PLANET) {
        for (int i = 0; i < V.nbody; i++) if (V.body[i].id == s_sel_id) { *az = V.body[i].az; *alt = V.body[i].alt; return true; }
        return false;
    }
    uint16_t ra;
    int16_t dec;
    if (s_sel_kind == SK_STAR && s_sel_id < SKY_NSTARS) { ra = SKY_STARS[s_sel_id].ra; dec = SKY_STARS[s_sel_id].dec; }
    else if (s_sel_kind == SK_DSO && s_sel_id < SKY_NMESSIER) { ra = SKY_DSO[s_sel_id].ra; dec = SKY_DSO[s_sel_id].dec; }
    else if (s_sel_kind == SK_CON && s_sel_id < SKY_NCONS) { ra = SKY_CONS[s_sel_id].ra; dec = SKY_CONS[s_sel_id].dec; }
    else return false;
    V3 h = mul(V.m, eq_dir(ra, dec));
    hor_azalt(h, az, alt);
    return true;
}
static void select(uint8_t kind, uint16_t id, bool centre)
{
    s_sel_kind = kind; s_sel_id = id;
    s_info_dirty = true;
    if (centre) {
        float az, alt;
        if (sel_position(&az, &alt)) { SET.az = az; SET.alt = alt; SET.flags |= VF_TRACK; }
    }
}

// ---------------------------------------------------------------- this screen
static const uint16_t BG = 0x0843, INK = 0xEF7D, DIM = 0x9CF3, ACC = 0xFDA0, BLU = 0x5D7F;

static void draw()
{
    using namespace gfx;
    gfx::red = SET.flags & VF_NIGHT;
    clear(BG);
    char b[64], d[32];
    double now = sim_now();
    // the top bar: time, date, how fast time runs, where
    rect(0, 0, W, 17, 0x10A6);
    fmt_time(now, b, sizeof b, false);
    int x = text(4, 13, b, INK, 1);
    fmt_time(now, d, sizeof d, true);
    text(x + 6, 12, d, DIM, 0);
    if (s_rate != 1) {
        if (s_rate == 0) snprintf(b, sizeof b, "paused");
        else snprintf(b, sizeof b, "%s%gx", s_rate < 0 ? "<< " : ">> ", fabs(s_rate));
        text_right(W - 4, 12, b, ACC, 0);
    } else if (s_gps_follow && s_gps.state == SKG_FIX) {
        snprintf(b, sizeof b, "GPS  %d sats", s_gps.sats);
        text_right(W - 4, 12, b, BLU, 0);
    } else if (s_gps_follow && s_gps.state == SKG_NOFIX) {
        text_right(W - 4, 12, "GPS: no fix", BLU, 0);
    } else text_right(W - 4, 12, SET.place, BLU, 0);
    if (!s_clock_ok) text_right(W - 4, 12, "clock not set: T", 0xF9A6, 0);
    switch (s_page) {
        case PG_INFO: {
            Info I;
            xSemaphoreTake(s_info_mux, portMAX_DELAY);
            I = s_info;
            xSemaphoreGive(s_info_mux);
            text(5, 38, I.title, I.tonight ? BLU : 0xFFFF, 2);
            text(5, 52, I.sub, ACC, 0);
            for (int i = 0; i < I.nlines; i++) text(5, 67 + i * 12, I.line[i], i == 0 && !I.tonight ? INK : DIM, 0);
            break;
        }
        case PG_SEARCH: {
            text(5, 36, "Find:", DIM, 1);
            snprintf(b, sizeof b, "%s_", s_query);
            text(48, 36, b, 0xFFFF, 1);
            for (int i = 0; i < s_nhits; i++) {
                if (i == s_hit_sel) rect(2, 42 + i * 14, W - 4, 14, 0x2A8F);
                static const char *const K[5] = {"", "star", "planet", "deep sky", "constellation"};
                text(8, 53 + i * 14, s_hits[i].label, 0xFFFF, 0);
                text_right(W - 8, 53 + i * 14, K[s_hits[i].kind], DIM, 0);
            }
            if (!s_nhits && s_query[0]) text(8, 60, "nothing by that name", DIM, 0);
            break;
        }
        case PG_PLACE: {
            text(5, 34, "Where are you?", 0xFFFF, 1);
            for (int k = -2; k <= 3; k++) {
                int i = s_city_sel + k;
                if (i < 0 || i >= NCITIES) continue;
                int y = 52 + (k + 2) * 13;
                if (k == 0) rect(2, y - 10, W - 4, 13, 0x2A8F);
                text(8, y, CITIES[i].name, k == 0 ? 0xFFFF : DIM, 0);
                snprintf(b, sizeof b, "%.2f, %.2f", CITIES[i].lat, CITIES[i].lon);
                text_right(W - 8, y, b, DIM, 0);
            }
            text(5, 131, "Enter: here   M: coordinates   G: GPS", DIM, 0);
            break;
        }
        case PG_COORDS:
            text(5, 36, "Latitude, longitude (degrees):", DIM, 0);
            snprintf(b, sizeof b, "%s_", s_coord_text);
            text(8, 60, b, 0xFFFF, 2);
            text(5, 90, "e.g.  33.68 73.05   (north +, east +)", DIM, 0);
            break;
        case PG_TIME:
            text(5, 36, "Date and local time:", DIM, 0);
            snprintf(b, sizeof b, "%s_", s_time_text);
            text(8, 60, b, 0xFFFF, 2);
            text(5, 90, "YYYY-MM-DD HH:MM   (sets the clock)", DIM, 0);
            break;
        case PG_HERE: {
            static const char *const C8[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
            auto g = s_gps;
            int y = 34;
            if (g.state == SKG_FIX) {
                snprintf(b, sizeof b, "%.4f %c   %.4f %c", fabs(g.flat), g.flat < 0 ? 'S' : 'N', fabs(g.flon), g.flon < 0 ? 'W' : 'E');
                text(5, y, b, 0xFFFF, 1);
                const char *q = g.hdop < 1.5f ? "very good" : g.hdop < 3 ? "good" : g.hdop < 6 ? "fair" : "poor";
                snprintf(b, sizeof b, "%s fix, %d of %d satellites, %s (~%.0f m)", g.fix_type == 2 ? "2D" : "3D", g.sats, g.inview, q, g.hdop * 2.5f);
                text(5, y += 14, b, DIM, 0);
                if (g.have_alt) snprintf(d, sizeof d, "%.0f m above sea level", g.alt); else snprintf(d, sizeof d, "height: needs a 3D fix");
                snprintf(b, sizeof b, "%s%s", d, s_gps_follow ? "" : "   (a place picked: G)");
                text(5, y += 12, b, DIM, 0);
            } else {
                text(5, y, g.state == SKG_NONE ? "No GPS heard" : "GPS: no fix yet", 0xFFFF, 1);
                if (g.state == SKG_NONE) snprintf(b, sizeof b, "module TX to Grove G1 or G2, VCC, GND");
                else snprintf(b, sizeof b, "%d satellites in view: under open sky, a minute", g.inview);
                text(5, y += 14, b, DIM, 0);
                snprintf(b, sizeof b, "showing the sky over %s", SET.place);
                text(5, y += 12, b, DIM, 0);
            }
            // what's above: the constellation straight up, the darkness, the Moon
            snprintf(b, sizeof b, "Straight up: %s", s_here.con[0] ? s_here.con : "-");
            text(5, y += 16, b, INK, 0);
            float sun = -90;
            const sk_body_t *moon = nullptr;
            for (int i = 0; i < V.nbody; i++) {
                if (V.body[i].id == SB_SUN) sun = V.body[i].alt;
                if (V.body[i].id == SB_MOON) moon = &V.body[i];
            }
            const char *dark = sun > 0 ? "day" : sun > -6 ? "civil twilight" : sun > -12 ? "nautical twilight" : sun > -18 ? "astronomical twilight" : "full dark";
            snprintf(b, sizeof b, "Sun %+.0f\x7f: %s", sun, dark);
            text(5, y += 12, b, DIM, 0);
            if (moon) {
                if (moon->alt > 0) snprintf(b, sizeof b, "Moon %.0f\x7f up in the %s, %d%% lit", moon->alt, C8[(int)((moon->az + 22.5f) / 45) % 8], moon->illum * 100 / 255);
                else snprintf(b, sizeof b, "Moon below the horizon, %d%% lit", moon->illum * 100 / 255);
                text(5, y += 12, b, DIM, 0);
            }
            if (g.have_time) {
                snprintf(b, sizeof b, "UTC %02d:%02d:%02d  sidereal %02d:%02d  clock: %s", g.hh, g.mm, g.ss, (int)s_here.lst, (int)(fmod(s_here.lst, 1) * 60),
                         g.clock_from_gps ? "GPS" : s_clock_ok ? "ok" : "not set");
                text(5, y += 12, b, DIM, 0);
            }
            text(5, 131, "L back   P places   G use the GPS   I tonight", 0x6B4D, 0);
            break;
        }
        case PG_KEYS: {
            static const char *const L[] = {
                "; . , /  look round (Fn faster)   - = zoom",
                "Enter centre+follow  Tab planets  S search",
                "Space pause  [ ] time speed  R now",
                "H J  -/+ hour     D F  -/+ day     P place",
                "C lines V con.names N star names M Milky Way",
                "G grid E ecliptic A air B ground O deep sky",
                "Z red  Fn[ ] bright  I info  T clock  L here",
            };
            for (int i = 0; i < 7; i++) text(4, 31 + i * 14, L[i], i % 2 ? DIM : INK, 0);
            snprintf(b, sizeof b, "Core 2 %d fps  (%d ms prepare, %d ms draw)", s_cyd_fps, s_cyd_ms[0], s_cyd_ms[1]);
            text(4, 131, b, 0x6B4D, 0);
            break;
        }
    }
    // the bottom: where the view points, how wide
    static const char *const C[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    if (s_page == PG_INFO) {
        snprintf(b, sizeof b, "looking %s %.0f\x7f  up %.0f\x7f  field %.0f\x7f%s", C[(int)((SET.az + 22.5f) / 45) % 8], SET.az, SET.alt, SET.fov,
                 (SET.flags & VF_TRACK) ? "  following" : "");
        rect(0, H - 13, W, 13, 0x10A6);
        text(4, H - 3, b, DIM, 0);
        if (hw::millis() - s_cyd_heard > 3000) text_right(W - 4, H - 3, "Core 2?", 0xF9A6, 0);
    }
    if (s_toast[0] && (int32_t)(s_toast_until - hw::millis()) > 0) {
        int w = text_w(s_toast, 1) + 16;
        rect((W - w) / 2, 58, w, 22, 0x2A8F);
        text((W - w) / 2 + 8, 74, s_toast, 0xFFFF, 1);
    }
    push();
}

// ---------------------------------------------------------------- keys
static uint64_t s_prev;
static void keys(float dt)
{
    kbd::poll();
    uint64_t h = kbd::held();
    uint64_t pr = h & ~s_prev;
    s_prev = h;
    auto P = [&](int k) { return (bool)((pr >> k) & 1); };
    auto Hd = [&](int k) { return is_held(h, k); };
    bool fn = Hd(K_FN);
    // pages that take typing
    if (s_page == PG_SEARCH || s_page == PG_COORDS || s_page == PG_TIME) {
        kbd::Event e;
        while (kbd::next_event(&e, 0)) {
            char *buf = s_page == PG_SEARCH ? s_query : s_page == PG_TIME ? s_time_text : s_coord_text;
            int cap = s_page == PG_SEARCH ? (int)sizeof s_query : s_page == PG_TIME ? (int)sizeof s_time_text : (int)sizeof s_coord_text;
            int n = strlen(buf);
            if (e.key == K_GRAVE || (e.key == K_G0)) { s_page = PG_INFO; return; }
            if (e.key == K_BS) { if (n) buf[n - 1] = 0; }
            else if (e.key == K_ENTER) {
                if (s_page == PG_SEARCH && s_nhits) { select(s_hits[s_hit_sel].kind, s_hits[s_hit_sel].id, true); s_page = PG_INFO; }
                else if (s_page == PG_TIME) {
                    int Y, Mo, D, hh, mm;
                    if (sscanf(s_time_text, "%d-%d-%d %d:%d", &Y, &Mo, &D, &hh, &mm) == 5 && Y >= 2000 && Y < 2100 && Mo >= 1 && Mo <= 12 && D >= 1 && D <= 31 && hh < 24 && mm < 60) {
                        struct tm tm = {};
                        tm.tm_year = Y - 1900; tm.tm_mon = Mo - 1; tm.tm_mday = D; tm.tm_hour = hh; tm.tm_min = mm;
                        // timegm by hand: the local time less the time zone
                        int64_t days = 0;
                        for (int y = 1970; y < Y; y++) days += (y % 4 == 0 && (y % 100 || y % 400 == 0)) ? 366 : 365;
                        static const int CUM[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
                        days += CUM[Mo - 1] + D - 1 + (Mo > 2 && Y % 4 == 0 && (Y % 100 || Y % 400 == 0) ? 1 : 0);
                        struct timeval tv = {(time_t)(days * 86400 + hh * 3600 + mm * 60 - s_tz * 60), 0};
                        settimeofday(&tv, nullptr);
                        s_clock_ok = true;
                        to_now(); s_bodies_at = -1e18; s_info_dirty = true; s_page = PG_INFO; toast("Clock set");
                    }
                }
                else if (s_page == PG_COORDS) {
                    float la, lo;
                    if (sscanf(s_coord_text, "%f %f", &la, &lo) == 2 || sscanf(s_coord_text, "%f,%f", &la, &lo) == 2) {
                        if (la >= -90 && la <= 90 && lo >= -180 && lo <= 180) {
                            SET.lat = la; SET.lon = lo; snprintf(SET.place, sizeof SET.place, "%.2f, %.2f", la, lo);
                            SET.placed = 1; settings_save(); s_bodies_at = -1e18; s_info_dirty = true; s_page = PG_INFO; toast("Place set");
                            s_gps_follow = false;
                        }
                    }
                }
                return;
            } else if (e.nav == N_UP && s_page == PG_SEARCH) { if (s_hit_sel > 0) s_hit_sel--; }
            else if (e.nav == N_DOWN && s_page == PG_SEARCH) { if (s_hit_sel + 1 < s_nhits) s_hit_sel++; }
            else if (e.ch && n < cap - 1) { buf[n] = e.ch; buf[n + 1] = 0; }
            if (s_page == PG_SEARCH) search();
        }
        return;
    }
    kbd::flush_events();
    if (s_page == PG_PLACE) {
        if (P(K_SEMI)) s_city_sel = s_city_sel > 0 ? s_city_sel - 1 : 0;
        if (P(K_DOT)) s_city_sel = s_city_sel + 1 < NCITIES ? s_city_sel + 1 : s_city_sel;
        if (P(K_ENTER)) {
            const City &c = CITIES[s_city_sel];
            SET.lat = c.lat; SET.lon = c.lon; snprintf(SET.place, sizeof SET.place, "%s", c.name);
            SET.placed = 1; settings_save(); s_bodies_at = -1e18; s_info_dirty = true; s_page = PG_INFO;
            s_gps_follow = false;
            toast(c.name);
        }
        if (P(K_G)) { s_gps_follow = true; s_gps_moved = true; s_page = PG_INFO; toast(s_gps.fix ? "GPS place" : "the GPS's place, once it has a fix"); }
        if (P(K_M)) { s_coord_text[0] = 0; s_page = PG_COORDS; }
        if (P(K_GRAVE)) s_page = PG_INFO;
        return;
    }
    if (s_page == PG_KEYS) { if (pr) s_page = PG_INFO; return; }
    if (s_page == PG_HERE) {
        if (P(K_L) || P(K_GRAVE) || P(K_I)) { s_page = PG_INFO; if (P(K_I)) { s_sel_kind = SK_NONE; s_info_dirty = true; } return; }
        if (P(K_G)) { s_gps_follow = true; s_gps_moved = true; toast(s_gps.fix ? "GPS place" : "the GPS's place, once it has a fix"); }
        if (P(K_P)) {
            s_page = PG_PLACE;
            for (int i = 0; i < NCITIES; i++) if (!strcmp(CITIES[i].name, SET.place)) s_city_sel = i;
        }
        return;
    }
    // looking around (held keys move smoothly; faster with Fn)
    float sp = SET.fov * (fn ? 1.6f : 0.55f) * dt;
    bool moved = false;
    if (Hd(K_SEMI)) { SET.alt += sp; moved = true; }
    if (Hd(K_DOT)) { SET.alt -= sp; moved = true; }
    if (Hd(K_COMMA)) { SET.az -= sp / fmaxf(0.2f, cosf(SET.alt * 0.0174533f)); moved = true; }
    if (Hd(K_SLASH)) { SET.az += sp / fmaxf(0.2f, cosf(SET.alt * 0.0174533f)); moved = true; }
    if (moved) SET.flags &= ~VF_TRACK;
    if (Hd(K_MINUS) && !fn) SET.fov *= 1 + 1.2f * dt;
    if (Hd(K_EQUAL) && !fn) SET.fov /= 1 + 1.2f * dt;
    SET.fov = fminf(220, fmaxf(1, SET.fov));
    SET.alt = fminf(90, fmaxf(-90, SET.alt));
    SET.az = fmodf(SET.az + 360, 360);
    // toggles
    struct { int key; uint16_t flag; const char *name; } T[] = {
        {K_C, VF_LINES, "constellation lines"}, {K_V, VF_CONNAMES, "constellation names"}, {K_N, VF_NAMES, "star names"},
        {K_M, VF_MILKY, "Milky Way"}, {K_G, VF_GRID, "grid"}, {K_E, VF_ECLIPTIC, "ecliptic"}, {K_A, VF_ATMOS, "atmosphere"},
        {K_B, VF_GROUND, "ground"}, {K_O, VF_DSO, "deep sky"}, {K_Z, VF_NIGHT, "night mode"},
    };
    for (auto &t : T)
        if (P(t.key)) {
            SET.flags ^= t.flag;
            char b[40];
            snprintf(b, sizeof b, "%s %s", t.name, (SET.flags & t.flag) ? "on" : "off");
            toast(b);
        }
    // time
    if (P(K_SPACE)) { set_rate(s_rate == 0 ? 1 : 0); toast(s_rate == 0 ? "time paused" : "time runs"); }
    if ((P(K_LBRACKET) || P(K_RBRACKET)) && !fn) {
        int i = 0;
        while (i < 12 && RATES[i] < s_rate) i++;
        if (P(K_RBRACKET)) i = (RATES[i] == s_rate && i < 12) ? i + 1 : i;
        else i = i > 0 ? i - 1 : 0;
        set_rate(RATES[i]);
    }
    if (P(K_H)) jump(-3600);
    if (P(K_J)) jump(3600);
    if (P(K_D)) jump(-86400);
    if (P(K_F)) jump(86400);
    if (P(K_H) || P(K_J) || P(K_D) || P(K_F)) { s_bodies_at = -1e18; s_info_dirty = true; }
    if (P(K_R)) { to_now(); s_bodies_at = -1e18; s_info_dirty = true; toast("now"); }
    // brightness (both screens)
    if (fn && (P(K_LBRACKET) || P(K_RBRACKET))) {
        int v = SET.bright + (P(K_RBRACKET) ? 10 : -10);
        SET.bright = (uint8_t)(v < 10 ? 10 : v > 100 ? 100 : v);
        lcd::brightness(SET.bright);
        uint8_t b = (uint8_t)(SET.bright * 255 / 100);
        send(SK_BRIGHT, &b, 1);
    }
    // picking
    if (P(K_ENTER)) { if (s_sel_kind != SK_NONE) select(s_sel_kind, s_sel_id, true); }
    if (P(K_TAB)) {
        // the next of the Sun, Moon and planets that is up
        int start = s_sel_kind == SK_PLANET ? s_sel_id + 1 : 0;
        for (int k = 0; k < SB_COUNT; k++) {
            int id = (start + k) % SB_COUNT;
            for (int i = 0; i < V.nbody; i++)
                if (V.body[i].id == id && V.body[i].alt > -2) { select(SK_PLANET, id, true); k = SB_COUNT; break; }
        }
    }
    if (P(K_GRAVE)) { s_sel_kind = SK_NONE; SET.flags &= ~VF_TRACK; s_info_dirty = true; }
    if (P(K_I)) { s_sel_kind = SK_NONE; s_info_dirty = true; }
    if (P(K_S)) { s_query[0] = 0; s_nhits = 0; s_page = PG_SEARCH; kbd::flush_events(); }
    if (P(K_P)) {
        s_page = PG_PLACE;
        for (int i = 0; i < NCITIES; i++) if (!strcmp(CITIES[i].name, SET.place)) s_city_sel = i;
    }
    if (P(K_Q)) s_page = PG_KEYS;
    if (P(K_L)) s_page = PG_HERE;
    if (P(K_T)) {
        char d[24];
        time_t now = (time_t)floor(sim_now() + s_tz * 60);
        struct tm tm;
        gmtime_r(&now, &tm);
        snprintf(d, sizeof d, "%04d-%02d-%02d %02d:%02d", tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday, tm.tm_hour, tm.tm_min);
        snprintf(s_time_text, sizeof s_time_text, "%s", d);
        s_page = PG_TIME;
        kbd::flush_events();
    }
}

// ---------------------------------------------------------------- the main loop
static void main_task(void *)
{
    TickType_t last = xTaskGetTickCount();
    int64_t prev = esp_timer_get_time();
    uint32_t frame = 0, saved_at = 0;
    Settings saved = SET;
    int16_t tx0 = 0, ty0 = 0, tlx = 0, tly = 0;
    bool tdown = false;
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(33));
        int64_t now_us = esp_timer_get_time();
        float dt = (now_us - prev) / 1e6f;
        prev = now_us;
        keys(dt);
        // the CYD: dragging turns the view, a tap picks
        Touch t;
        while (xQueueReceive(s_touch, &t, 0) == pdTRUE) {
            if (t.state == 1) { tdown = true; tx0 = tlx = t.x; ty0 = tly = t.y; }
            else if (t.state == 2 && tdown) {
                float k = SET.fov / 320.0f;
                SET.az -= (t.x - tlx) * k / fmaxf(0.2f, cosf(SET.alt * 0.0174533f));
                SET.alt += (t.y - tly) * k;
                SET.alt = fminf(90, fmaxf(-90, SET.alt));
                SET.az = fmodf(SET.az + 360, 360);
                if (abs(t.x - tx0) + abs(t.y - ty0) > 6) SET.flags &= ~VF_TRACK;
                tlx = t.x; tly = t.y;
            } else if (t.state == 0) tdown = false;
            else if (t.state == 3 && t.x > 0) {   // a pinch: the field of view by the ratio of the fingers' spread
                SET.fov = fminf(220, fmaxf(1, SET.fov * (t.x / 1000.0f)));
                tdown = false;
            }
        }
        sk_look_t lk;
        if (xQueueReceive(s_look, &lk, 0) == pdTRUE) {   // the CYD-S3's finger has the view
            SET.az = fmodf(lk.az + 360, 360);
            SET.alt = fminf(90, fmaxf(-90, lk.alt));
            SET.fov = fminf(220, fmaxf(1, lk.fov));
            if (lk.untrack) SET.flags &= ~VF_TRACK;
        }
        Cmd cm;
        while (xQueueReceive(s_cmd, &cm, 0) == pdTRUE) {
            if (cm.cmd == SKC_FLAG && cm.arg < 16) {
                SET.flags ^= (uint16_t)(1u << cm.arg);
            } else if (cm.cmd == SKC_TIME) {
                switch (cm.arg) {
                    case SKT_NOW: to_now(); break;
                    case SKT_PAUSE: set_rate(s_rate == 0 ? 1 : 0); break;
                    case SKT_HOUR_BACK: jump(-3600); break;
                    case SKT_HOUR_ON: jump(3600); break;
                    case SKT_DAY_BACK: jump(-86400); break;
                    case SKT_DAY_ON: jump(86400); break;
                    case SKT_SLOWER: case SKT_FASTER: {
                        int i = 0;
                        while (i < 12 && RATES[i] < s_rate) i++;
                        if (cm.arg == SKT_FASTER) i = (RATES[i] == s_rate && i < 12) ? i + 1 : i;
                        else i = i > 0 ? i - 1 : 0;
                        set_rate(RATES[i]);
                        break;
                    }
                }
                s_bodies_at = -1e18;
                s_info_dirty = true;
            } else if (cm.cmd == SKC_GOTO) select(cm.arg, cm.id, true);
            else if (cm.cmd == SKC_UNPICK) { s_sel_kind = SK_NONE; SET.flags &= ~VF_TRACK; s_info_dirty = true; }
            else if (cm.cmd == SKC_GPS_PLACE) { s_gps_follow = true; s_gps_moved = true; }
        }
        if (s_gps_moved && s_gps_follow) {   // the GPS's place
            s_gps_moved = false;
            portENTER_CRITICAL(&s_gps_mux);
            bool fix = s_gps.fix;
            double la = s_gps.lat, lo = s_gps.lon;
            portEXIT_CRITICAL(&s_gps_mux);
            if (fix) {
                SET.lat = (float)la; SET.lon = (float)lo;
                snprintf(SET.place, sizeof SET.place, "GPS %.2f, %.2f", la, lo);
                SET.placed = 2;
                s_bodies_at = -1e18; s_info_dirty = true;
                if (s_page == PG_PLACE) s_page = PG_INFO;
            }
        }
        if (s_bodies_stale) { s_bodies_stale = false; s_bodies_at = -1e18; }
        if (s_info_stale) { s_info_stale = false; s_info_dirty = true; }
        Pick pk;
        while (xQueueReceive(s_pick, &pk, 0) == pdTRUE) {
            if (pk.kind == SK_NONE) { s_sel_kind = SK_NONE; s_info_dirty = true; }
            else select(pk.kind, pk.id, false);
        }
        // the sky now
        double sim = sim_now();
        astro_time_t at = sky_time_from_unix(sim);
        bool bodies = fabs(sim - s_bodies_at) > (fabs(s_rate) > 100 ? 0 : 0.5);
        xSemaphoreTake(s_astro, portMAX_DELAY);
        sky_compute(V, at, SET.lat, SET.lon, bodies);
        xSemaphoreGive(s_astro);
        if (bodies) s_bodies_at = sim;
        if (frame % 30 == 0) {
            xSemaphoreTake(s_astro, portMAX_DELAY);
            double lst = fmod(Astronomy_SiderealTime(&at) + SET.lon / 15.0 + 48, 24);
            astro_constellation_t con = Astronomy_Constellation(lst, SET.lat);
            xSemaphoreGive(s_astro);
            s_here.lst = lst;
            snprintf(s_here.con, sizeof s_here.con, "%s", con.status == ASTRO_SUCCESS ? con.name : "");
        }
        if (SET.flags & VF_TRACK) {
            float az, alt;
            if (sel_position(&az, &alt)) { SET.az = az; SET.alt = alt; }
        }
        V.seq = frame;
        V.az = SET.az; V.alt = SET.alt; V.fov = SET.fov;
        V.flags = SET.flags;
        V.sel_kind = s_sel_kind; V.sel_id = s_sel_id;
        V.bright = SET.bright;
        send(SK_VIEW, &V, sizeof V);
        // the time and place for the CYD-S3's corner, and what's picked when it changes
        if (frame % 15 == 0) {
            sk_status_t st = {};
            fmt_time(sim, st.time, sizeof st.time, false);
            fmt_time(sim, st.date, sizeof st.date, true);
            snprintf(st.place, sizeof st.place, "%s", SET.place);
            portENTER_CRITICAL(&s_gps_mux);
            st.gps = (uint8_t)s_gps.state;
            st.sats = (uint8_t)s_gps.sats;
            portEXIT_CRITICAL(&s_gps_mux);
            st.gps_place = s_gps_follow;
            st.clock_ok = s_clock_ok;
            st.paused = s_rate == 0;
            st.rate = (float)s_rate;
            st.lat = SET.lat; st.lon = SET.lon;
            send(SK_STATUS, &st, sizeof st);
        }
        static uint32_t sent_ver = ~0u;
        if (s_info_ver != sent_ver || s_send_info) {
            s_send_info = false;
            sk_info_t in = {};
            xSemaphoreTake(s_info_mux, portMAX_DELAY);
            sent_ver = s_info_ver;
            in.kind = s_info.tonight ? (uint8_t)SK_NONE : s_sel_kind;
            in.id = s_sel_id;
            in.tonight = s_info.tonight;
            snprintf(in.title, sizeof in.title, "%s", s_info.title);
            snprintf(in.sub, sizeof in.sub, "%s", s_info.sub);
            for (int i = 0; i < 3 && i < s_info.nlines; i++) snprintf(in.line[i], sizeof in.line[i], "%s", s_info.line[i]);
            xSemaphoreGive(s_info_mux);
            send(SK_INFO, &in, sizeof in);
        }
        if ((frame & 1) == 0) draw();
        if (frame == 4) esp_ota_mark_app_valid_cancel_rollback();
        // remember the view and settings now and then
        if (memcmp(&saved, &SET, sizeof SET) && hw::millis() - saved_at > 10000) { settings_save(); saved = SET; saved_at = hw::millis(); }
        frame++;
    }
}

extern "C" void app_main()
{
    tdk_return_start();
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    settings_load();
    s_tz = tz_minutes();
    s_clock_ok = real_now() > 1735689600;   // after 2025: the clock was set (TinyDeck Home syncs it)
    to_now();
    hw::init();
    lcd::init();
    lcd::brightness(SET.bright);
    kbd::init();
    s_astro = xSemaphoreCreateMutex();
    s_info_mux = xSemaphoreCreateMutex();
    link_start();
    {
        uint8_t b = (uint8_t)(SET.bright * 255 / 100);
        send(SK_BRIGHT, &b, 1);
    }
    if (!SET.placed) {   // first time: where are you? (start near Home's time zone)
        s_page = PG_PLACE;
        float want = s_tz / 4.0f, best = 1e9f;
        for (int i = 0; i < NCITIES; i++) { float d = fabsf(CITIES[i].lon - want); if (d < best) { best = d; s_city_sel = i; } }
    }
    lcd::dev().startWrite();
    ESP_LOGI(TAG, "TinyDeck Sky: %.2f %.2f %s, clock %s", SET.lat, SET.lon, SET.place, s_clock_ok ? "ok" : "not set");
    xTaskCreatePinnedToCore(astro_task, "astro", 12288, nullptr, 3, nullptr, 0);
    xTaskCreatePinnedToCore(gps_task, "gps", 6144, nullptr, 4, nullptr, 0);
    xTaskCreatePinnedToCore(main_task, "view", 16384, nullptr, 8, nullptr, 1);
}
