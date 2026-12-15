// TinyDeck Maps, the Cardputer: offline city maps. The SD card holds the cities (/sd/maps/<City>,
// made on the PC by tools/mkmap.py from OpenStreetMap); this side serves their tiles to the CYD,
// which draws the map, and shows an overview, the street under the map's centre, and search.
//
// Map      ; . , /  move (held; Shift: faster)     = -  zoom       type  search
//          Enter  back to the pin    Del  clear the pin    \  day / night    Tab or `  cities
//          Space  where you are (and follow you)     [  trails near you     ]  ]  end the hike
// A GPS module on the Grove port (its TX on G1 or G2, any usual baud: found by listening) puts you on the
// map: the first fix opens the city you're in (when the card has it) and the map follows you.
// Search   type   ; .  pick (the CYD shows each one)   Enter  go there   `  back where you were
// Cities   ; .  pick   Enter  open
// Trails   ; .  pick   Tab  trails / camping   Enter  its card (and the CYD shows it)   Enter again: hike it
// A hike starts by itself too, at a trailhead (shared/hike.h follows it); it's kept across a trip to Home.
// G0 held 2 s: TinyDeck Home.
#include "hw.h"
#include "kbd.h"
#include "lcd.h"
#include "board.h"
#include "sdcard.h"
#include "pack.h"
#include "tdk_return.h"
#include "theme.h"
#include "cpui.h"
#include "maplink.h"
#include "mapsearch.h"
#include "maptrails.h"
#include "hike.h"
#include "nmea.h"
#include "driver/uart.h"
#include "driver/gpio.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "esp_ota_ops.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include <string>
#include <vector>
#include <algorithm>
#include <string.h>
#include <time.h>
#include <math.h>

using namespace kbd;
static const char *TAG = "maps";
static const uart_port_t PORT = UART_NUM_1;
static const uint8_t CYD_BRIGHT = 170;
static const int BRIGHT = 70, DIMMED = 6;

// ---------------------------------------------------------------- time (TinyDeck Home's time zone)
static int s_tz;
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
static uint32_t local_now()
{
    time_t t = time(nullptr);
    return t > 1700000000 ? (uint32_t)(t + s_tz * 60) : 0;
}

// ---------------------------------------------------------------- the link
static SemaphoreHandle_t s_tx;
static volatile uint32_t s_tx_total;        // bytes sent to the CYD
static volatile uint32_t s_cyd_read;        // bytes it says it has read (ML_ACK)
static volatile int32_t s_ack_offset;       // their difference when the counts were last lined up
static void send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[ML_MAX + 8];
    xSemaphoreTake(s_tx, portMAX_DELAY);
    int len = ml_frame(buf, type, p, n);
    uart_write_bytes(PORT, buf, len);
    s_tx_total += len;
    xSemaphoreGive(s_tx);
}
// the tile sender waits while more than ML_WINDOW bytes are unread on the CYD (it is busy drawing);
// if it hears nothing for a while (the CYD restarted, bytes were lost) the counts are lined up again
static void wait_for_room(int next)
{
    uint32_t t0 = hw::millis();
    while ((int32_t)(s_tx_total - (s_cyd_read + s_ack_offset)) + next > ML_WINDOW) {
        if (hw::millis() - t0 > 800) { s_ack_offset = (int32_t)(s_tx_total - s_cyd_read); return; }
        vTaskDelay(1);
    }
}

// what the CYD says
static volatile bool s_hello = true, s_touched;
// what a touch on the CYD asks (ML_DO), handed from the link's task to the main one
struct Do { uint8_t what, a[15]; uint8_t n; };
static QueueHandle_t s_dos;
static SemaphoreHandle_t s_mux;   // the view below, and the wanted tiles
static struct {
    uint32_t x, y;
    float z;
    uint8_t flags;
    char street[48], hood[48];
    uint32_t at;          // when it came (0: never)
    uint32_t rev;
} s_view;
struct Want { uint8_t li; uint16_t tx, ty; };
static Want s_want[8];
static int s_nwant;
static uint32_t s_pack_id;        // the open pack (0: none)
static std::string s_pack_dir;    // its folder

static void rx_task(void *)
{
    ml_parser_t ps = {};
    static uint8_t rx[256];
    for (;;) {
        int n = uart_read_bytes(PORT, rx, sizeof rx, pdMS_TO_TICKS(20));
        for (int i = 0; i < n; i++) {
            uint8_t type;
            const uint8_t *p;
            int len;
            if (!ml_feed(&ps, rx[i], &type, &p, &len)) continue;
            switch (type) {
                case ML_HELLO: s_hello = true; s_cyd_read = 0; s_ack_offset = (int32_t)s_tx_total; break;   // it counts from 0 again
                case ML_TOUCH: s_touched = true; break;
                case ML_DO:
                    if (len >= 1 && s_dos) {
                        Do d = {p[0], {0}, (uint8_t)(len - 1 > 15 ? 15 : len - 1)};
                        memcpy(d.a, p + 1, d.n);
                        xQueueSend(s_dos, &d, 0);
                    }
                    break;
                case ML_ACK: if (len >= 4) s_cyd_read = ml_get32(p); break;
                case ML_WANT:
                    if (len >= 4) {
                        xSemaphoreTake(s_mux, portMAX_DELAY);
                        if (ml_get32(p) == s_pack_id) {
                            s_nwant = 0;
                            for (int k = 4; k + 5 <= len && s_nwant < 8; k += 5) s_want[s_nwant++] = {p[k], ml_get16(p + k + 1), ml_get16(p + k + 3)};
                        }
                        xSemaphoreGive(s_mux);
                    }
                    break;
                case ML_VIEW:
                    if (len >= 13) {
                        xSemaphoreTake(s_mux, portMAX_DELAY);
                        s_view.x = ml_get32(p), s_view.y = ml_get32(p + 4), s_view.z = ml_get16(p + 8) / 256.0f, s_view.flags = p[10];
                        int a = p[11];
                        if (12 + a < len) {
                            int b = p[12 + a];
                            if (13 + a + b <= len) {
                                int ka = a < 47 ? a : 47, kb = b < 47 ? b : 47;
                                memcpy(s_view.street, p + 12, ka), s_view.street[ka] = 0;
                                memcpy(s_view.hood, p + 13 + a, kb), s_view.hood[kb] = 0;
                            }
                        }
                        s_view.at = hw::millis() | 1;
                        s_view.rev++;
                        xSemaphoreGive(s_mux);
                    }
                    break;
            }
        }
    }
}

// serves the tiles the CYD wants, from the card, one after another
static void tile_task(void *)
{
    static uint8_t buf[mapfmt::MAX_TILE];
    static uint8_t m[13 + ML_CHUNK];
    pack::Reader rd;
    for (;;) {
        xSemaphoreTake(s_mux, portMAX_DELAY);
        std::string dir = s_pack_dir;
        uint32_t id = s_pack_id;
        Want w = {};
        bool have = s_nwant > 0;
        if (have) {
            w = s_want[0];
            memmove(s_want, s_want + 1, (s_nwant - 1) * sizeof(Want));
            s_nwant--;
        }
        xSemaphoreGive(s_mux);
        if (!id) { if (rd.is_open()) rd.close(); vTaskDelay(pdMS_TO_TICKS(20)); continue; }
        if (rd.dir != dir || !rd.is_open()) rd.open(dir);
        if (!have) { vTaskDelay(pdMS_TO_TICKS(4)); continue; }
        int n = rd.read(w.li, w.tx, w.ty, buf, sizeof buf);
        if (n < 0) continue;   // it will be asked for again
        ml_put32(m, id);
        m[4] = w.li;
        ml_put16(m + 5, w.tx);
        ml_put16(m + 7, w.ty);
        ml_put16(m + 9, (uint16_t)n);
        int off = 0;
        do {
            int k = n - off < ML_CHUNK ? n - off : ML_CHUNK;
            ml_put16(m + 11, (uint16_t)off);
            memcpy(m + 13, buf + off, k);
            wait_for_room(13 + k + 7);
            send(ML_TILE, m, 13 + k);
            off += k;
        } while (off < n);
    }
}

static void link_start()
{
    s_tx = xSemaphoreCreateMutex();
    uart_config_t cfg = {};
    cfg.baud_rate = tdk_link_baud();   // 5 Mbaud to a CYD-S3, 2 to the classic CYD
    cfg.data_bits = UART_DATA_8_BITS;
    cfg.parity = UART_PARITY_DISABLE;
    cfg.stop_bits = UART_STOP_BITS_1;
    cfg.flow_ctrl = UART_HW_FLOWCTRL_DISABLE;
    cfg.source_clk = UART_SCLK_DEFAULT;
    uart_driver_install(PORT, 2048, 8192, 0, nullptr, 0);
    uart_param_config(PORT, &cfg);
    uart_set_pin(PORT, PIN_CYD_TX, PIN_CYD_RX, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    gpio_set_pull_mode((gpio_num_t)PIN_CYD_RX, GPIO_PULLUP_ONLY);
    if (!s_dos) s_dos = xQueueCreate(8, sizeof(Do));
    xTaskCreatePinnedToCore(rx_task, "mlrx", 4096, nullptr, 11, nullptr, 0);
    xTaskCreatePinnedToCore(tile_task, "tiles", 6144, nullptr, 9, nullptr, 0);
}

static void send_goto(uint32_t x, uint32_t y, float z, uint8_t flags)
{
    uint8_t m[11];
    ml_put32(m, x);
    ml_put32(m + 4, y);
    ml_put16(m + 8, (uint16_t)(z * 256));
    m[10] = flags;
    send(ML_GOTO, m, 11);
}

// ---------------------------------------------------------------- the GPS (Grove port, receive only)
static const uart_port_t GPS_UART = UART_NUM_2;
static const int GPS_PINS[2] = {1, 2};
static const int GPS_BAUDS[] = {9600, 115200, 38400, 57600, 19200, 4800};
static portMUX_TYPE s_me_mux = portMUX_INITIALIZER_UNLOCKED;
static struct {
    MlGps g;              // as sent to the CYD
    double lat, lon;
    bool ever;            // a fix has come since the app started
    bool have_alt;        // the module gives a height
    uint32_t seq;         // goes up with each fix (a hike takes each one)
} s_me;
static volatile bool s_first_fix;   // for the main task: find the city, follow

static void merc(double lat, double lon, uint32_t *x, uint32_t *y)
{
    double fx = (lon + 180) / 360 * 4294967296.0;
    double sn = sin(lat * M_PI / 180);
    double fy = (0.5 - log((1 + sn) / (1 - sn)) / (4 * M_PI)) * 4294967296.0;
    *x = (uint32_t)(fx < 0 ? 0 : fx > 4294967295.0 ? 4294967295.0 : fx);
    *y = (uint32_t)(fy < 0 ? 0 : fy > 4294967295.0 ? 4294967295.0 : fy);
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
    uint32_t t0 = 0, last_ok = 0, sent_at = 0;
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
        }
        int n = uart_read_bytes(GPS_UART, buf, sizeof buf, pdMS_TO_TICKS(50));
        now = hw::millis();
        bool epoch = false;
        for (int i = 0; i < n; i++) {
            if (nmea_feed(L, (char)buf[i], line, sizeof line) != 1) continue;
            nmea_parse(g, line, now);
            good++;
            last_ok = now;
            if (strstr(line, "RMC") || strstr(line, "GGA")) epoch = true;
        }
        if (!locked && good >= 2) { locked = true; ESP_LOGI(TAG, "GPS on G%d at %d baud", GPS_PINS[cand % 2], GPS_BAUDS[cand / 2]); }
        // to the CYD: at each new fix (a second apart at most), and once a second anyway
        if (!(epoch && now - sent_at > 600) && now - sent_at < 1000) continue;
        sent_at = now;
        bool fix = locked && now - g.fix_at < 3000 && (g.quality > 0 || g.rmc_valid) && g.have_pos;
        MlGps m = {};
        m.state = !locked ? MGS_NONE : fix ? MGS_FIX : MGS_NOFIX;
        m.sats = (uint8_t)g.used;
        if (fix) {
            uint32_t x, y;
            merc(g.lat, g.lon, &x, &y);
            m.x = x, m.y = y;
            float acc = g.hdop > 0 ? g.hdop * 2.5f : 10;   // the module's 2.5 m (CEP) times the geometry's spread
            m.acc_dm = (uint16_t)(acc * 10 > 65000 ? 65000 : acc * 10);
            m.speed_d10 = (uint16_t)(g.have_speed ? g.speed_kmh * 10 : 0);
            m.moving = g.have_speed && g.speed_kmh > 3;
            m.course_d10 = (uint16_t)(g.course * 10);
            m.alt_m = (int16_t)(g.have_alt ? g.alt : 0);
        }
        bool first = false;
        portENTER_CRITICAL(&s_me_mux);
        if (!fix && s_me.ever) {   // keep where it was last (the CYD greys the dot)
            m.x = s_me.g.x, m.y = s_me.g.y, m.acc_dm = s_me.g.acc_dm;
        }
        s_me.g = m;
        if (fix) {
            s_me.lat = g.lat, s_me.lon = g.lon;
            first = !s_me.ever;
            s_me.ever = true;
            s_me.have_alt = g.have_alt;
            s_me.seq++;
        }
        portEXIT_CRITICAL(&s_me_mux);
        if (first) s_first_fix = true;
        send(ML_GPS, &m, sizeof m);
    }
}

// ---------------------------------------------------------------- state
enum Mode { CITIES, MAP, SEARCH, NOSD, TRAILS, TRAIL };   // TRAILS: the list; TRAIL: one's card
static Mode s_mode = CITIES;
static std::vector<pack::City> s_cities;
static int s_csel;
static pack::SdSource s_mini;             // the overview's tiles
static bool s_night, s_debug;
static int s_battery = -1;
static bool s_charging, s_dim;
static uint32_t s_last_key, s_opened_at;
static struct { bool on; uint32_t x, y; float z; char name[80]; } s_pin;
// search
static char s_query[48];
static int s_qlen;
static msearch::Search s_search;
static msearch::Result s_res[12];
static int s_nres, s_rsel, s_rtop;
static uint32_t s_typed_at, s_sel_at;
static bool s_search_due, s_preview_due;
static struct { uint32_t x, y; float z; bool pin; } s_before;   // where the map was when search began

static uint32_t ms() { return hw::millis(); }

// ---------------------------------------------------------------- settings
static void save_prefs()
{
    nvs_handle_t h;
    if (nvs_open("tdmaps", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "night", s_night);
    if (!s_pack_dir.empty()) nvs_set_str(h, "city", s_pack_dir.c_str());
    if (s_view.at && s_pack_id) {
        uint32_t v[4] = {s_pack_id, s_view.x, s_view.y, (uint32_t)(s_view.z * 256)};
        nvs_set_blob(h, "view", v, sizeof v);
    }
    nvs_commit(h);
    nvs_close(h);
}
static std::string pref_city()
{
    nvs_handle_t h;
    char b[128] = "";
    size_t n = sizeof b;
    if (nvs_open("tdmaps", NVS_READONLY, &h) == ESP_OK) {
        uint8_t v;
        if (nvs_get_u8(h, "night", &v) == ESP_OK) s_night = v;
        nvs_get_str(h, "city", b, &n);
        nvs_close(h);
    }
    return b;
}
static bool pref_view(uint32_t id, uint32_t *x, uint32_t *y, float *z)
{
    nvs_handle_t h;
    uint32_t v[4];
    size_t n = sizeof v;
    bool ok = false;
    if (nvs_open("tdmaps", NVS_READONLY, &h) == ESP_OK) {
        ok = nvs_get_blob(h, "view", v, &n) == ESP_OK && n == sizeof v && v[0] == id;
        nvs_close(h);
    }
    if (ok) *x = v[1], *y = v[2], *z = v[3] / 256.0f;
    return ok;
}

// ---------------------------------------------------------------- the open city
static void trails_opened();
static void send_pack()
{
    uint8_t m[4 + sizeof(mapfmt::Header) + mapfmt::MAX_LEVELS * sizeof(mapfmt::Level)];
    const mrender::Pack &pk = s_mini.rd.pk;
    ml_put32(m, s_pack_id);
    int n = 4;
    if (s_pack_id && pk.ok) {
        memcpy(m + 4, &pk.hdr, sizeof pk.hdr);
        memcpy(m + 4 + sizeof pk.hdr, pk.lv, pk.nlv * sizeof(mapfmt::Level));
        n += sizeof pk.hdr + pk.nlv * sizeof(mapfmt::Level);
    }
    send(ML_PACK, m, n);
    uint8_t s[3] = {(uint8_t)s_night, CYD_BRIGHT, (uint8_t)s_debug};
    send(ML_SET, s, 3);
}

static bool open_city(int i)
{
    if (i < 0 || i >= (int)s_cities.size()) return false;
    if (!s_mini.rd.open(s_cities[i].dir)) return false;
    s_mini.cache.clear();
    s_mini.cache.budget = 72 * 1024;
    uint32_t id = pack::id_of(s_cities[i].dir);
    xSemaphoreTake(s_mux, portMAX_DELAY);
    s_pack_dir = s_cities[i].dir;
    s_pack_id = id;
    s_nwant = 0;
    s_view.at = 0;
    s_view.street[0] = s_view.hood[0] = 0;
    xSemaphoreGive(s_mux);
    s_pin.on = false;
    s_csel = i;
    send_pack();
    uint32_t x, y;
    float z;
    if (pref_view(id, &x, &y, &z)) send_goto(x, y, z, 0);   // where you left it
    s_mode = MAP;
    s_opened_at = ms();
    save_prefs();
    trails_opened();
    return true;
}

// where you are: open the city that has it (when the open one doesn't), then the CYD follows you
static void end_search(bool go);
static void locate()
{
    portENTER_CRITICAL(&s_me_mux);
    MlGps m = s_me.g;
    bool ever = s_me.ever;
    portEXIT_CRITICAL(&s_me_mux);
    if (ever && m.state == MGS_FIX) {
        auto inside = [&](const mapfmt::Header &h) { return m.x >= h.x0 && m.x <= h.x1 && m.y >= h.y0 && m.y <= h.y1; };
        bool in = s_pack_id && s_mini.rd.pk.ok && inside(s_mini.rd.pk.hdr);
        for (int i = 0; !in && i < (int)s_cities.size(); i++) {
            pack::Reader r;
            if (r.open(s_cities[i].dir) && r.pk.ok && inside(r.pk.hdr)) {
                r.close();
                in = open_city(i);
            }
        }
        if (s_mode == SEARCH) end_search(false);
        if (in && s_mode == CITIES) s_mode = MAP;
    }
    uint8_t on = 1;
    send(ML_FOLLOW, &on, 1);   // (no fix yet: the CYD says so, and follows once one comes)
}

// ---------------------------------------------------------------- trails and hikes
// The open city's trails.dat: the trails and camps near you (or the map's centre), a card for one (its
// line drawn on the CYD), and a hike along one, started by hand or by itself when you're at a trailhead.
static mtrails::File s_tf;
// the list: up to T_MAX nearest, named a page at a time (a page is what one ML_LIST can carry)
static constexpr int T_MAX = 240, T_PAGE = mapui::T_PAGE;
static char s_tname[T_PAGE][44], s_tdetail[T_PAGE][40];
static uint32_t s_tid[T_MAX];
static float s_tdist[T_MAX];
static int s_ntrails, s_tsel, s_tfirst = -1;   // s_tfirst: the page named (-1: none yet)
static bool s_tcamps, s_tfrom_you;
static mtrails::Info s_tinfo;              // the one on its card
static float s_taway = -1;
static Mode s_card_back = MAP;             // where its card goes back to
static uint32_t s_pts[mtrails::MAX_PTS * 2];   // its line, on the way to the CYD
static int s_npts;
static hike::Track s_htrack;               // the hiked trail's line
static mtrails::Info s_hinfo;
static hike::Hike s_hike;
static MlHike s_hlink;                     // as last sent
static uint32_t s_hike_sent, s_end_armed_at, s_hike_saved;
static uint32_t s_skip[8], s_skip_until[8];   // trails not to start by themselves again for a while
// trails that start (or end) near you, for starting a hike by itself: looked for again every km or so
static struct { uint32_t id; uint32_t sx, sy, ex, ey; uint8_t flags; uint32_t len; } s_near[24];
static int s_nnear;
static uint32_t s_near_x, s_near_y, s_near_pack;
static uint32_t s_arrive_id = mtrails::NONE, s_arrive_n;
static uint32_t s_fix_seen;

static bool me_fix(MlGps *m)
{
    portENTER_CRITICAL(&s_me_mux);
    *m = s_me.g;
    bool ever = s_me.ever;
    portEXIT_CRITICAL(&s_me_mux);
    return ever && m->state == MGS_FIX;
}
// where "near" is: you (with a fix, on this map), else the map's centre
static bool ref_point(double *x, double *y)
{
    MlGps m;
    const mapfmt::Header &h = s_mini.rd.pk.hdr;
    if (me_fix(&m) && s_mini.rd.pk.ok && m.x >= h.x0 && m.x <= h.x1 && m.y >= h.y0 && m.y <= h.y1) { *x = m.x, *y = m.y; return true; }
    if (s_view.at) *x = s_view.x, *y = s_view.y;
    else *x = h.cx, *y = h.cy;
    return false;
}
static bool imperial() { return s_mini.rd.pk.ok ? s_mini.rd.pk.hdr.units : true; }
static int32_t day_seconds()
{
    uint32_t t = local_now();
    return t ? (int32_t)(t % 86400) : -1;
}

// the page with the picked one in it, named
static void trails_page()
{
    int first = s_tsel / T_PAGE * T_PAGE;
    if (first == s_tfirst) return;
    s_tfirst = first;
    for (int i = first; i < s_ntrails && i < first + T_PAGE; i++) {
        char *nm = s_tname[i - first], *dt = s_tdetail[i - first];
        mtrails::Info in;
        if (!s_tf.info(s_tid[i], in)) { snprintf(nm, 44, "?"), dt[0] = 0; continue; }
        snprintf(nm, 44, "%s", in.name);
        mapui::row_detail(dt, 40, in, s_tdist[i], imperial());
    }
}
// near you while the map follows you, else near the map's centre (so moving the map shows another place's)
static void trails_refresh()
{
    double x, y;
    s_tfrom_you = ref_point(&x, &y);
    if (s_tfrom_you && s_view.at && !(s_view.flags & MV_FOLLOW)) {
        x = s_view.x, y = s_view.y;
        s_tfrom_you = false;
    }
    s_ntrails = s_tf.nearest(x, y, s_tcamps, s_tid, s_tdist, T_MAX);
    if (s_tsel >= s_ntrails) s_tsel = s_ntrails ? s_ntrails - 1 : 0;
    s_tfirst = -1;
    trails_page();
}
static void end_search(bool go);
static void open_trails()
{
    if (s_mode == SEARCH) end_search(false);
    s_mode = TRAILS;
    s_tsel = 0;
    trails_refresh();
}

// the line (s_pts) to the CYD, a frame at a time, within what it can take
static void send_track(uint32_t id, const uint32_t *pts, int n)
{
    static uint8_t m[8 + 128 * 8];
    int first = 0;
    do {
        int k = n - first < 128 ? n - first : 128;
        ml_put32(m, id);
        ml_put16(m + 4, (uint16_t)n);
        ml_put16(m + 6, (uint16_t)first);
        for (int i = 0; i < k; i++) ml_put32(m + 8 + i * 8, pts[(first + i) * 2]), ml_put32(m + 12 + i * 8, pts[(first + i) * 2 + 1]);
        wait_for_room(8 + k * 8 + 7);
        send(ML_TRACK, m, 8 + k * 8);
        first += k;
    } while (first < n);
}
static void send_card(uint8_t show)
{
    static uint8_t m[ML_MAX];
    int k;
    if (s_mode == TRAIL && s_tinfo.id != mtrails::NONE) k = hike::trail_to_link(m, sizeof m, s_tinfo, s_taway, show);
    else {
        MlTrail t = {};
        t.id = NO_TRAIL;
        memcpy(m, &t, sizeof t);
        k = sizeof t;
        m[k++] = 0, m[k++] = 0, m[k++] = 0, m[k++] = 0;
    }
    wait_for_room(k + 7);
    send(ML_TRAIL, m, k);
    if (s_mode == TRAIL && s_tinfo.id != mtrails::NONE) send_track(s_tinfo.id, s_pts, s_npts);
    else if (s_hike.state == hike::ON) send_track(s_hike.id, s_htrack.pt, s_htrack.n);   // the hike's line again
}
// a trail's or camp's card (fit: the CYD shows all of it above the card)
static void show_trail(uint32_t id, bool fit, Mode back)
{
    if (!s_tf.info(id, s_tinfo, s_pts, mtrails::MAX_PTS, &s_npts)) return;
    double x, y;
    ref_point(&x, &y);
    s_taway = (float)(hypot(s_tinfo.e.sx - x, s_tinfo.e.sy - y) * mtrails::mpu(y));
    if (s_tinfo.e.kind != mtrails::TK_CAMP && !(s_tinfo.e.flags & mtrails::TF_LOOP))
        s_taway = fminf(s_taway, (float)(hypot(s_tinfo.e.ex - x, s_tinfo.e.ey - y) * mtrails::mpu(y)));
    if (s_mode == SEARCH) end_search(false);
    s_card_back = back;
    s_mode = TRAIL;
    send_card(fit ? TS_FIT : 0);
}
static void close_trail()
{
    if (s_mode != TRAIL) return;
    s_mode = s_card_back == TRAILS ? TRAILS : MAP;
    s_tinfo.id = mtrails::NONE;
    send_card(0);
}

// ---- a hike
static void skip_for(uint32_t id, uint32_t ms_long)
{
    int k = 0;
    for (int i = 1; i < 8; i++)
        if (s_skip_until[i] < s_skip_until[k]) k = i;
    s_skip[k] = id, s_skip_until[k] = ms() + ms_long;
}
static bool skipped(uint32_t id)
{
    for (int i = 0; i < 8; i++)
        if (s_skip[i] == id && (int32_t)(s_skip_until[i] - ms()) > 0) return true;
    return false;
}
static void send_hike()
{
    s_hike.to_link(s_hlink, s_hinfo.name, s_hinfo.e.flags & mtrails::TF_LOOP, day_seconds());
    send(ML_HIKE, &s_hlink, sizeof s_hlink);
    s_hike_sent = ms();
}
static void save_hike()
{
    nvs_handle_t h;
    if (nvs_open("tdmaps", NVS_READWRITE, &h) != ESP_OK) return;
    if (s_hike.state == hike::ON) {
        hike::Hike::Saved sv;
        s_hike.save(sv, s_pack_id);
        nvs_set_blob(h, "hike", &sv, sizeof sv);
    } else nvs_erase_key(h, "hike");
    nvs_commit(h);
    nvs_close(h);
    s_hike_saved = ms();
}
// the line of trail id into the hike's track (backwards: you start from its far end)
static bool load_hike_track(uint32_t id, bool backwards)
{
    int n = 0;
    if (!s_tf.info(id, s_hinfo, s_htrack.pt, mtrails::MAX_PTS, &n) || n < 2) return false;
    if (backwards) {
        for (int i = 0; i < n / 2; i++)
            for (int c = 0; c < 2; c++) std::swap(s_htrack.pt[i * 2 + c], s_htrack.pt[(n - 1 - i) * 2 + c]);
    }
    s_htrack.n = n;
    s_htrack.measure();
    return true;
}
static void start_hike(uint32_t id, bool automatic, bool backwards)
{
    if (s_hike.state == hike::ON) skip_for(s_hike.id, 30 * 60000);   // the one left: not again by itself soon
    if (!load_hike_track(id, backwards)) return;
    float kmh = s_hinfo.e.est_min ? s_hinfo.e.len_m / 1000.0f / (s_hinfo.e.est_min / 60.0f) : 4;
    s_hike.begin(id, s_htrack, kmh, automatic, ms());
    MlGps m;
    if (me_fix(&m)) s_hike.fix(ms(), m.x, m.y, m.acc_dm / 10.0f, m.speed_d10 / 10.0f, false, 0);
    if (s_mode == TRAIL || s_mode == TRAILS || s_mode == SEARCH) {
        if (s_mode == SEARCH) end_search(false);
        s_mode = MAP;
        s_tinfo.id = mtrails::NONE;
    }
    send_card(0);   // the card goes; the hike's line shows
    send_hike();
    uint8_t on = 1;
    send(ML_FOLLOW, &on, 1);
    save_hike();
    ESP_LOGI(TAG, "hike: %s (%u m)%s%s", s_hinfo.name, (unsigned)s_hinfo.e.len_m, automatic ? ", by itself" : "", backwards ? ", from its end" : "");
}
static void end_hike()
{
    if (s_hike.state != hike::ON) return;
    s_hike.end();
    skip_for(s_hike.id, 60 * 60000);
    send_hike();
    save_hike();
}
static void close_summary()
{
    if (s_hike.state != hike::DONE) return;
    s_hike.close();
    send_hike();
    save_hike();
}

// trails that start (or end) within 3 km of (x, y): kept to check each fix against
static void scan_near(uint32_t x, uint32_t y)
{
    s_nnear = 0;
    s_near_x = x, s_near_y = y, s_near_pack = s_pack_id;
    uint32_t ids[24];
    float d[24];
    int n = s_tf.nearest(x, y, false, ids, d, 24);
    for (int i = 0; i < n && d[i] < 3000; i++) {
        mtrails::Entry e;
        if (!s_tf.entry(ids[i], e)) continue;
        s_near[s_nnear++] = {ids[i], e.sx, e.sy, e.ex, e.ey, e.flags, e.len_m};
    }
}
// Each fix: the hike's numbers; without a hike, whether you're at a trailhead (two fixes running, at walking
// speed or slower: not driving past) and if so, a hike along that trail (the one on the card first).
static void hike_fix()
{
    MlGps m;
    uint32_t seq;
    bool alt;
    portENTER_CRITICAL(&s_me_mux);
    m = s_me.g, seq = s_me.seq, alt = s_me.have_alt;
    portEXIT_CRITICAL(&s_me_mux);
    if (seq == s_fix_seen || m.state != MGS_FIX) return;
    s_fix_seen = seq;
    float acc = m.acc_dm / 10.0f, kmh = m.speed_d10 / 10.0f;
    if (s_hike.state == hike::ON) {
        uint8_t was = s_hike.state;
        s_hike.fix(ms(), m.x, m.y, acc, kmh, alt, m.alt_m);
        if (s_hike.state != was) { skip_for(s_hike.id, 60 * 60000); save_hike(); }   // there
        send_hike();
        return;
    }
    if (s_hike.state != hike::OFF || !s_tf.is_open() || acc > 30 || kmh > 7) { s_arrive_n = 0; return; }
    double mpu = mtrails::mpu(m.y);
    if (s_near_pack != s_pack_id || hypot((double)m.x - s_near_x, (double)m.y - s_near_y) * mpu > 1000) scan_near(m.x, m.y);
    float reach = 30 + (acc < 20 ? acc : 20) * 0.5f;
    int best = -1;
    bool back = false;
    float bd = 1e9f;
    for (int i = 0; i < s_nnear; i++) {
        if (skipped(s_near[i].id)) continue;
        for (int end = 0; end < 2; end++) {
            if (end && (s_near[i].flags & mtrails::TF_LOOP)) break;
            double dx = (double)m.x - (end ? s_near[i].ex : s_near[i].sx), dy = (double)m.y - (end ? s_near[i].ey : s_near[i].sy);
            float d = (float)(hypot(dx, dy) * mpu);
            if (d > reach) continue;
            // the trail on the card wins; then the nearest; a few metres either way: the longer
            float score = d - (s_mode == TRAIL && s_tinfo.id == s_near[i].id ? 1000 : 0) - s_near[i].len / 1000.0f;
            if (score < bd) bd = score, best = i, back = end;
        }
    }
    if (best < 0) { s_arrive_n = 0; return; }
    uint32_t id = s_near[best].id;
    s_arrive_n = id == s_arrive_id ? s_arrive_n + 1 : 1;
    s_arrive_id = id;
    if (s_arrive_n >= 2) { s_arrive_n = 0; start_hike(id, true, back); }
}
// a hike that was under way when the app last stopped (a trip to Home): on again
static void resume_hike()
{
    nvs_handle_t h;
    hike::Hike::Saved sv;
    size_t n = sizeof sv;
    bool ok = false;
    if (nvs_open("tdmaps", NVS_READONLY, &h) == ESP_OK) {
        ok = nvs_get_blob(h, "hike", &sv, &n) == ESP_OK && n == sizeof sv && sv.magic == 0x48494B31 && sv.pack == s_pack_id;
        nvs_close(h);
    }
    if (!ok || !load_hike_track(sv.id, false)) return;
    s_hike.restore(sv, s_htrack, ms());
    send_hike();
    ESP_LOGI(TAG, "hike resumed: %s, %.0f m along", s_hinfo.name, sv.along);
}
static void trails_opened()
{
    s_tf.open(s_pack_dir.c_str());
    s_ntrails = 0;
    s_nnear = 0;
    s_near_pack = 0;
    if (s_hike.state == hike::OFF) resume_hike();
}

// ---------------------------------------------------------------- the overview (grey, the CYD's view in blue)
using cpui::MY;
using cpui::MH;
static uint8_t s_mfb[LCD_W * MH];
static uint16_t s_mpal[256];
static mrender::Renderer s_mr;
static uint32_t s_mini_rev = ~0u, s_mini_at;
static float s_mini_z;
static double s_mini_cx, s_mini_cy;

static void mini_palette()
{
    uint16_t pal[256];
    mstyle::palette(pal, true);
    for (int i = 0; i < 256; i++) {
        uint16_t c = pal[i];
        int r = (c >> 11) << 3, g = ((c >> 5) & 63) << 2, b = (c & 31) << 3;
        int y = (r * 77 + g * 150 + b * 29) >> 8;
        y = 12 + y * 9 / 10;
        c = th::c565(y, y, y);
        s_mpal[i] = (uint16_t)((c >> 8) | (c << 8));
    }
}

static void render_mini()
{
    xSemaphoreTake(s_mux, portMAX_DELAY);
    double cx = s_view.x, cy = s_view.y;
    float z = s_view.z;
    bool have = s_view.at != 0;
    s_mini_rev = s_view.rev;
    xSemaphoreGive(s_mux);
    const mrender::Pack &pk = s_mini.rd.pk;
    if (!have && pk.ok) cx = pk.hdr.cx, cy = pk.hdr.cy, z = pk.hdr.zoom / 256.0f;
    float floor_z = pk.ok && pk.lv[0].t < 9 ? pk.lv[0].t - 1.0f : 9;   // a whole state goes further out
    s_mini_z = z - 3 < floor_z ? floor_z : z - 3;
    s_mini_cx = cx, s_mini_cy = cy;
    s_mini.cache.frame++;
    mrender::View v = {cx, cy, s_mini_z};
    s_mr.render(s_mfb, LCD_W, MH, v, pk, s_mini);
    s_mini_at = ms();
}

// ---------------------------------------------------------------- drawing (shared/cpui.h)
static Screen s_screen(LCD_W, LCD_H, LCD_H);
static std::vector<cpui::CityRow> s_rows;

static cpui::State ui_state()
{
    cpui::State st;
    st.mode = s_mode == MAP ? cpui::MAP : s_mode == SEARCH ? cpui::SEARCH : s_mode == CITIES ? cpui::CITIES : s_mode == TRAILS ? cpui::TRAILS
              : s_mode == TRAIL ? cpui::TRAIL : cpui::NOSD;
    st.tname = s_tname, st.tdetail = s_tdetail, st.ntrails = s_ntrails, st.tsel = s_tsel, st.tfirst = s_tfirst < 0 ? 0 : s_tfirst;
    st.camps = s_tcamps, st.from_you = s_tfrom_you, st.no_trails = !s_tf.is_open();
    st.trail = s_tinfo.id != mtrails::NONE ? &s_tinfo : nullptr, st.trail_away = s_taway;
    st.hike = &s_hlink;
    st.end_armed = s_end_armed_at && ms() - s_end_armed_at < 3000;
    st.city = s_cities.empty() ? "Maps" : s_cities[s_csel].name.c_str();
    st.clock = local_now();
    st.battery = s_battery, st.charging = s_charging;
    st.imperial = s_mini.rd.pk.ok ? s_mini.rd.pk.hdr.units : true;
    st.mfb = s_mini_at ? s_mfb : nullptr;
    st.mpal = s_mpal;
    st.mini_cx = s_mini_cx, st.mini_cy = s_mini_cy, st.mini_z = s_mini_z;
    st.have_view = s_view.at != 0;
    st.vx = s_view.x, st.vy = s_view.y, st.vz = s_view.z, st.vflags = s_view.flags;
    st.street = s_view.street, st.hood = s_view.hood;
    st.pin = s_pin.on, st.px = s_pin.x, st.py = s_pin.y;
    portENTER_CRITICAL(&s_me_mux);
    MlGps m = s_me.g;
    bool ever = s_me.ever;
    portEXIT_CRITICAL(&s_me_mux);
    st.gps = m.state, st.sats = m.sats, st.me = ever;
    st.mx = m.x, st.my = m.y;
    st.acc_m = m.acc_dm / 10.0f, st.speed_kmh = m.speed_d10 / 10.0f, st.course = m.course_d10 / 10.0f, st.moving = m.moving;
    st.follow = s_view.at && (s_view.flags & MV_FOLLOW);
    st.hints = ms() - s_opened_at < 7000;
    st.query = s_query;
    st.caret = (ms() - s_typed_at) % 1060 < 640;
    st.searching = s_search_due;
    st.res = s_res, st.nres = s_nres, st.rsel = s_rsel, st.rtop = s_rtop;
    s_rows.clear();
    for (auto &c : s_cities) s_rows.push_back({c.name.c_str(), c.region.c_str(), c.bytes});
    st.cities = s_rows.data(), st.ncities = (int)s_rows.size(), st.csel = s_csel;
    return st;
}

// ---------------------------------------------------------------- keys
static uint8_t held_bits()
{
    uint64_t h = kbd::held();
    uint8_t b = 0;
    if (kbd::is_held(h, K_SEMI)) b |= MI_UP;
    if (kbd::is_held(h, K_DOT)) b |= MI_DOWN;
    if (kbd::is_held(h, K_COMMA)) b |= MI_LEFT;
    if (kbd::is_held(h, K_SLASH)) b |= MI_RIGHT;
    if (b && kbd::is_held(h, K_SHIFT)) b |= MI_FAST;
    return b;
}

static void start_search(char first)
{
    s_before.x = s_view.x, s_before.y = s_view.y, s_before.z = s_view.z, s_before.pin = s_pin.on;
    s_qlen = 0;
    s_query[0] = 0;
    if (first) s_query[s_qlen++] = first, s_query[s_qlen] = 0;
    s_nres = s_rsel = s_rtop = 0;
    s_typed_at = ms();
    s_search_due = s_qlen > 0;
    s_mode = SEARCH;
}

static void end_search(bool go)
{
    s_mode = MAP;
    if (go && s_rsel < s_nres && (s_res[s_rsel].kind == mapfmt::K_TRAIL || s_res[s_rsel].kind == mapfmt::K_CAMP)) {
        uint32_t id = s_tf.find(s_res[s_rsel].x, s_res[s_rsel].y, s_res[s_rsel].name);   // a trail: its card
        if (id != mtrails::NONE) {
            if (!s_pin.on) send_goto(0, 0, 0, MG_UNPIN | MG_NOMOVE);
            show_trail(id, true, MAP);
            return;
        }
    }
    if (go && s_rsel < s_nres) {
        const msearch::Result &r = s_res[s_rsel];
        s_pin.on = true, s_pin.x = r.x, s_pin.y = r.y, s_pin.z = r.zoom;
        snprintf(s_pin.name, sizeof s_pin.name, "%s", r.name);
        send_goto(r.x, r.y, r.zoom, MG_PIN | MG_FLY);
    } else if (s_before.x) {   // back where it was
        if (s_pin.on) send_goto(s_pin.x, s_pin.y, s_pin.z, MG_PIN | MG_NOMOVE);
        else send_goto(0, 0, 0, MG_UNPIN | MG_NOMOVE);
        send_goto(s_before.x, s_before.y, s_before.z, MG_FLY);
    }
}

static void map_key(const Event &e)
{
    if (s_hike.state == hike::DONE && (e.key == K_ENTER || e.key == K_GRAVE || e.key == K_BS)) { close_summary(); return; }
    if (e.key == K_LBRACKET) { open_trails(); return; }
    if (e.key == K_RBRACKET && s_hike.state == hike::ON) {   // twice: the hike ends
        if (s_end_armed_at && ms() - s_end_armed_at < 3000) { s_end_armed_at = 0; end_hike(); }
        else s_end_armed_at = ms() | 1;
        return;
    }
    if (e.key == K_EQUAL) { int8_t s = e.repeat ? 1 : 4; send(ML_ZOOM, &s, 1); return; }
    if (e.key == K_MINUS) { int8_t s = e.repeat ? -1 : -4; send(ML_ZOOM, &s, 1); return; }
    if (e.key == K_SEMI || e.key == K_DOT || e.key == K_COMMA || e.key == K_SLASH) return;   // held: moving
    if (e.key == K_TAB || e.key == K_GRAVE) { s_mode = CITIES; save_prefs(); return; }
    if (e.key == K_SPACE) { locate(); return; }
    if (e.key == K_ENTER) {
        if (s_pin.on) send_goto(s_pin.x, s_pin.y, s_pin.z, MG_PIN | MG_FLY | MG_KEEP_ZOOM);
        return;
    }
    if (e.key == K_BS) { if (s_pin.on) { s_pin.on = false; send_goto(0, 0, 0, MG_UNPIN | MG_NOMOVE); } return; }
    if (e.key == K_BSLASH || (e.ctrl && e.key == K_D)) {
        if (e.key == K_BSLASH) s_night = !s_night;
        else s_debug = !s_debug;   // Ctrl+D: the CYD shows its frame time, memory and tiles
        uint8_t s[3] = {(uint8_t)s_night, CYD_BRIGHT, (uint8_t)s_debug};
        send(ML_SET, s, 3);
        save_prefs();
        return;
    }
    if (e.ch && !e.ctrl && !e.fn && ((e.ch >= 'a' && e.ch <= 'z') || (e.ch >= 'A' && e.ch <= 'Z') || (e.ch >= '0' && e.ch <= '9'))) start_search(e.ch);
}

static void search_key(const Event &e)
{
    int prev = s_rsel;
    if (e.key == K_GRAVE || e.key == K_G0) { end_search(false); return; }
    if (e.key == K_ENTER) { if (s_nres) end_search(true); return; }
    if (e.key == K_SEMI || e.nav == N_UP) { if (s_rsel > 0) s_rsel--; }
    else if (e.key == K_DOT || e.nav == N_DOWN || e.key == K_TAB) { if (s_rsel + 1 < s_nres) s_rsel++; }
    else if (e.key == K_BS) {
        if (e.ctrl) s_qlen = 0;
        else if (s_qlen) s_qlen--;
        else { end_search(false); return; }
        s_query[s_qlen] = 0;
        s_typed_at = ms();
        s_search_due = true;
    } else if (e.ch && !e.ctrl && !e.fn && s_qlen < (int)sizeof s_query - 1 && e.key != K_COMMA && e.key != K_SLASH) {
        s_query[s_qlen++] = e.ch;
        s_query[s_qlen] = 0;
        s_typed_at = ms();
        s_search_due = true;
    }
    if (s_rsel != prev) { s_sel_at = ms(); s_preview_due = true; }
    if (s_rsel < s_rtop) s_rtop = s_rsel;
    if (s_rsel >= s_rtop + 4) s_rtop = s_rsel - 3;
}

static void trails_key(const Event &e)
{
    if (e.key == K_SEMI || e.nav == N_UP) { if (s_tsel > 0) s_tsel--, trails_page(); }
    else if (e.key == K_DOT || e.nav == N_DOWN) { if (s_tsel + 1 < s_ntrails) s_tsel++, trails_page(); }
    else if (e.key == K_TAB) { s_tcamps = !s_tcamps; s_tsel = 0; trails_refresh(); }
    else if (e.key == K_ENTER || e.nav == N_RIGHT) { if (s_tsel < s_ntrails) show_trail(s_tid[s_tsel], true, TRAILS); }
    else if (e.key == K_GRAVE || e.key == K_BS || e.key == K_LBRACKET || e.key == K_G0) s_mode = MAP;
}

static void trail_key(const Event &e)
{
    if (e.key == K_ENTER && s_tinfo.e.kind != mtrails::TK_CAMP && !(s_hike.state == hike::ON && s_hike.id == s_tinfo.id)) start_hike(s_tinfo.id, false, false);
    else if (e.key == K_GRAVE || e.key == K_BS || e.key == K_G0) close_trail();
}

static void cities_key(const Event &e)
{
    int n = (int)s_cities.size();
    if (e.key == K_SEMI || e.nav == N_UP) { if (s_csel > 0) s_csel--; }
    else if (e.key == K_DOT || e.nav == N_DOWN) { if (s_csel + 1 < n) s_csel++; }
    else if (e.key == K_ENTER || e.nav == N_RIGHT) open_city(s_csel);
    else if ((e.key == K_GRAVE || e.key == K_TAB) && s_pack_id) s_mode = MAP;
    else if (e.key == K_SPACE) locate();
}

// ---------------------------------------------------------------- the loop
static void input_task(void *)
{
    for (;;) { kbd::poll(); vTaskDelay(pdMS_TO_TICKS(5)); }
}

static void before_home() { save_prefs(); save_hike(); }

// ---------------------------------------------------------------- the CYD's touch: what's open, and what a tap asks
static uint32_t s_list_hash;
static void send_list(bool force)
{
    static uint8_t m[ML_MAX];
    int k = 0;
    uint8_t kind = s_mode == CITIES ? LK_CITIES : s_mode == SEARCH ? LK_SEARCH : s_mode == TRAILS ? LK_TRAILS : LK_NONE;
    int n = 0, first = 0, sel = 0;
    if (kind == LK_CITIES) {
        n = (int)s_cities.size(), sel = s_csel;
        first = sel > 10 ? sel - 10 : 0;
        if (n - first > 20) n = first + 20;
    } else if (kind == LK_SEARCH) n = s_nres > 12 ? 12 : s_nres, sel = s_rsel;
    else if (kind == LK_TRAILS) {
        first = s_tfirst < 0 ? 0 : s_tfirst, sel = s_tsel;
        n = s_ntrails < first + T_PAGE ? s_ntrails : first + T_PAGE;
    }
    m[k++] = kind;
    m[k++] = (uint8_t)sel;
    m[k++] = (uint8_t)first;
    m[k++] = (uint8_t)(n - first);
    m[k++] = (uint8_t)((kind == LK_CITIES && s_pack_id ? LF_BACK : 0) | (kind == LK_SEARCH && s_search_due ? LF_BUSY : 0) |
                       (kind == LK_TRAILS ? LF_BACK | (s_tcamps ? LF_CAMPS : 0) | (s_tfrom_you ? LF_FROM_YOU : 0) | (s_tf.is_open() ? 0 : LF_NO_TRAILS) |
                                               (n < s_ntrails ? LF_MORE : 0) : 0));
    auto put = [&](const char *t, int cap) {
        int a = (int)strlen(t);
        if (a > cap) a = cap;
        if (k + 1 + a > (int)sizeof m) a = (int)sizeof m - k - 1;
        m[k++] = (uint8_t)a;
        memcpy(m + k, t, a);
        k += a;
    };
    char hd[40] = "";
    if (kind == LK_TRAILS) {
        const char *w = s_tfrom_you ? "near you" : "near the map";
        if (s_ntrails > T_PAGE) snprintf(hd, sizeof hd, "%s \x95 %d-%d", w, first + 1, n);
        else snprintf(hd, sizeof hd, "%s", w);
    }
    put(kind == LK_SEARCH ? s_query : hd, 60);
    char d[48];
    for (int i = first; i < n && k < (int)sizeof m - 90; i++) {
        if (kind == LK_CITIES) {
            const pack::City &c = s_cities[i];
            snprintf(d, sizeof d, "%s%s%.0f MB", c.region.c_str(), c.region.empty() ? "" : ", ", c.bytes / 1048576.0);
            put(c.name.c_str(), 43);
            put(d, 39);
        } else if (kind == LK_TRAILS) {
            put(s_tname[i - first], 43);
            put(s_tdetail[i - first], 39);
        } else {
            put(s_res[i].name, 43);
            put(s_res[i].detail, 39);
        }
    }
    uint32_t h = 2166136261u;
    for (int i = 0; i < k; i++) h = (h ^ m[i]) * 16777619u;
    if (!force && h == s_list_hash) return;
    s_list_hash = h;
    send(ML_LIST, m, k);
}

static void touch_do(const Do &d)
{
    switch (d.what) {
        case DO_NIGHT: {
            s_night = !s_night;
            uint8_t s3[3] = {(uint8_t)s_night, CYD_BRIGHT, (uint8_t)s_debug};
            send(ML_SET, s3, 3);
            save_prefs();
            break;
        }
        case DO_SEARCH:
            if (s_mode == TRAIL) close_trail();
            if (s_mode == TRAILS) s_mode = MAP;
            if (s_mode == MAP && s_pack_id) start_search(0);
            break;
        case DO_CITIES:
            if (s_mode == TRAIL) close_trail();
            if (s_mode == MAP || s_mode == SEARCH || s_mode == TRAILS) { if (s_mode == SEARCH) end_search(false); s_mode = CITIES; save_prefs(); }
            break;
        case DO_PICK:
            if (d.n < 1) break;
            if (s_mode == CITIES && d.a[0] < s_cities.size()) { s_csel = d.a[0]; open_city(s_csel); }
            else if (s_mode == SEARCH && d.a[0] < s_nres) { s_rsel = d.a[0]; end_search(true); }
            else if (s_mode == TRAILS && d.a[0] < s_ntrails) { s_tsel = d.a[0]; trails_page(); show_trail(s_tid[s_tsel], true, TRAILS); }
            break;
        case DO_BACK:
            if (s_mode == SEARCH) end_search(false);
            else if (s_mode == CITIES && s_pack_id) s_mode = MAP;
            else if (s_mode == TRAILS) s_mode = MAP;
            else if (s_mode == TRAIL) close_trail();
            break;
        case DO_TRAILS:
            if (s_mode == TRAIL) close_trail();
            if (s_pack_id && (s_mode == MAP || s_mode == SEARCH || s_mode == TRAILS)) open_trails();
            break;
        case DO_TAB:
            if (s_mode == TRAILS && d.n >= 1 && (d.a[0] != 0) != s_tcamps) { s_tcamps = d.a[0]; s_tsel = 0; trails_refresh(); }
            break;
        case DO_PAGE:   // the next (1) or the nearer (0) page of the trails list
            if (s_mode == TRAILS && d.n >= 1 && s_tfirst >= 0) {
                int f = s_tfirst + (d.a[0] ? T_PAGE : -T_PAGE);
                if (f >= 0 && f < s_ntrails) { s_tsel = f; trails_page(); }
            }
            break;
        case DO_TRAIL:
            if (d.n >= 4 && s_pack_id) show_trail(ml_get32(d.a), true, s_mode == TRAILS ? TRAILS : MAP);
            break;
        case DO_CLOSE:
            if (s_mode == TRAIL) close_trail();
            else close_summary();
            break;
        case DO_START:
            if (s_mode == TRAIL && s_tinfo.e.kind != mtrails::TK_CAMP && !(s_hike.state == hike::ON && s_hike.id == s_tinfo.id)) start_hike(s_tinfo.id, false, false);
            break;
        case DO_END: end_hike(); break;
        case DO_PIN:   // a pin dropped by a long press: the CYD shows it already
            if (d.n >= 10) {
                s_pin.on = true;
                s_pin.x = ml_get32(d.a), s_pin.y = ml_get32(d.a + 4), s_pin.z = ml_get16(d.a + 8) / 256.0f;
                snprintf(s_pin.name, sizeof s_pin.name, "Dropped pin");
            }
            break;
        case DO_UNPIN:
            if (s_pin.on) { s_pin.on = false; send_goto(0, 0, 0, MG_UNPIN | MG_NOMOVE); }
            break;
    }
}

static void main_task(void *)
{
    uint32_t last_batt = 0, last_mount = 0, last_input = 0, last_save = 0, frame = 0;
    uint8_t sent_bits = 0;
    for (;;) {
        uint32_t now = ms();
        Event e;
        while (kbd::next_event(&e, 0)) {
            s_last_key = now;
            if (s_dim) { s_dim = false; lcd::brightness(BRIGHT); }
            switch (s_mode) {
                case MAP: map_key(e); break;
                case SEARCH: search_key(e); break;
                case CITIES: cities_key(e); break;
                case TRAILS: trails_key(e); break;
                case TRAIL: trail_key(e); break;
                case NOSD: break;
            }
        }
        if (s_touched) { s_touched = false; s_last_key = now; if (s_dim) { s_dim = false; lcd::brightness(BRIGHT); } }
        {
            Do d;
            while (s_dos && xQueueReceive(s_dos, &d, 0)) { touch_do(d); s_last_key = now; }
        }
        // the CYD (re)started: tell it everything
        if (s_hello) {
            s_hello = false;
            send_pack();
            if (s_view.at) send_goto(s_view.x, s_view.y, s_view.z, 0);
            if (s_pin.on) send_goto(s_pin.x, s_pin.y, s_pin.z, MG_PIN | MG_NOMOVE);
            send_list(true);
            if (s_hike.state != hike::OFF) send_hike();
            if (s_mode == TRAIL || s_hike.state == hike::ON) send_card(0);   // the card, the line
        }
        send_list(false);   // cities, search or trails open: the CYD shows them to tap
        if (s_first_fix && s_mode != NOSD) { s_first_fix = false; if (s_mode != SEARCH && s_hike.state != hike::ON) locate(); }
        // trails: each fix (a hike's numbers, or a trailhead reached); the hike's clock, and its numbers once a second
        if (s_pack_id) hike_fix();
        s_hike.tick(now);
        if (s_hike.state == hike::ON && now - s_hike_sent > 1000) send_hike();
        if (s_hike.state == hike::ON && now - s_hike_saved > 30000) save_hike();
        if (s_end_armed_at && now - s_end_armed_at > 3000) s_end_armed_at = 0;
        // moving: the keys held now
        uint8_t bits = s_mode == MAP ? held_bits() : 0;
        if (bits) s_last_key = now;
        if (bits != sent_bits || (bits && now - last_input > 150)) { send(ML_INPUT, &bits, 1); sent_bits = bits; last_input = now; }
        // search: a moment after the typing stops; the pick shows on the CYD a moment after it moves
        if (s_mode == SEARCH && s_search_due && now - s_typed_at > 140) {
            s_search_due = false;
            s_nres = s_qlen ? s_search.run(s_pack_dir.c_str(), s_query, s_before.x, s_before.y, s_res, 12) : 0;
            s_rsel = s_rtop = 0;
            s_sel_at = now;
            s_preview_due = s_nres > 0;
        }
        if (s_mode == SEARCH && s_preview_due && now - s_sel_at > 260 && s_rsel < s_nres) {
            s_preview_due = false;
            const msearch::Result &r = s_res[s_rsel];
            send_goto(r.x, r.y, r.zoom, MG_PIN | MG_FLY);
        }
        // no card: look again now and then
        if (s_mode == NOSD && now - last_mount > 2000) {
            last_mount = now;
            if (sdcard::mount()) { pack::scan(s_cities); s_mode = CITIES; }
        }
        if (now - last_batt > 5000 || !last_batt) {
            last_batt = now | 1;
            s_battery = hw::battery_pct();
            s_charging = hw::battery_volts() > 4.22f;
        }
        if (!s_dim && now - s_last_key > 60000) { s_dim = true; lcd::brightness(DIMMED); }
        if (s_mode == MAP && now - last_save > 15000) { last_save = now; save_prefs(); }
        // the overview follows the CYD (not too often)
        if (s_mode == MAP && s_pack_id && s_view.rev != s_mini_rev && now - s_mini_at > 90) render_mini();
        if (s_mode == MAP && s_pack_id && !s_mini_at) render_mini();
        cpui::State st = ui_state();
        s_screen.render([&](Gfx &g) { cpui::draw(g, st); }, 0, LCD_H, false, [] { lcd::lock(); }, [] { lcd::unlock(); });
        if (++frame == 10) esp_ota_mark_app_valid_cancel_rollback();
        vTaskDelay(pdMS_TO_TICKS(16));
    }
}

extern "C" void app_main()
{
    tdk_before_home = before_home;
    tdk_return_start();
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) { nvs_flash_erase(); nvs_flash_init(); }
    s_tz = tz_minutes();
    s_mux = xSemaphoreCreateMutex();
    hw::init();
    lcd::init();
    lcd::brightness(BRIGHT);
    kbd::init();
    link_start();
    s_screen.begin(&lcd::dev(), true);
    mini_palette();
    s_mr.label_scale = 0.25f;
    s_mr.night = true;
    s_mr.markers = false;
    std::string last = pref_city();
    if (sdcard::mount()) {
        pack::scan(s_cities);
        int pick = -1;
        for (int i = 0; i < (int)s_cities.size(); i++)
            if (s_cities[i].dir == last) pick = i;
        if (pick < 0 && s_cities.size() == 1) pick = 0;
        if (pick >= 0) open_city(pick);
        else s_mode = CITIES;
    } else s_mode = NOSD;
    s_last_key = ms();
    ESP_LOGI(TAG, "TinyDeck Maps: %d cities", (int)s_cities.size());
    xTaskCreatePinnedToCore(input_task, "input", 4096, nullptr, 12, nullptr, 0);
    xTaskCreatePinnedToCore(main_task, "maps", 16384, nullptr, 8, nullptr, 1);
    xTaskCreatePinnedToCore(gps_task, "gps", 6144, nullptr, 7, nullptr, 0);
}
