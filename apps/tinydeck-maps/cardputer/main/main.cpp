// TinyDeck Maps, the Cardputer: offline city maps. The SD card holds the cities (/sd/maps/<City>,
// made on the PC by tools/mkmap.py from OpenStreetMap); this side serves their tiles to the CYD,
// which draws the map, and shows an overview, the street under the map's centre, and search.
//
// Map      ; . , /  move (held; Shift: faster)     = -  zoom       type  search
//          Enter  back to the pin    Del  clear the pin    \  day / night    Tab or `  cities
// Search   type   ; .  pick (the CYD shows each one)   Enter  go there   `  back where you were
// Cities   ; .  pick   Enter  open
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
    cfg.baud_rate = ML_BAUD;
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

// ---------------------------------------------------------------- state
enum Mode { CITIES, MAP, SEARCH, NOSD };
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
    return true;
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
    s_mini_z = z - 3 < 9 ? 9 : z - 3;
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
    st.mode = s_mode == MAP ? cpui::MAP : s_mode == SEARCH ? cpui::SEARCH : s_mode == CITIES ? cpui::CITIES : cpui::NOSD;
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
    if (e.key == K_EQUAL) { int8_t s = e.repeat ? 1 : 4; send(ML_ZOOM, &s, 1); return; }
    if (e.key == K_MINUS) { int8_t s = e.repeat ? -1 : -4; send(ML_ZOOM, &s, 1); return; }
    if (e.key == K_SEMI || e.key == K_DOT || e.key == K_COMMA || e.key == K_SLASH) return;   // held: moving
    if (e.key == K_TAB || e.key == K_GRAVE) { s_mode = CITIES; save_prefs(); return; }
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

static void cities_key(const Event &e)
{
    int n = (int)s_cities.size();
    if (e.key == K_SEMI || e.nav == N_UP) { if (s_csel > 0) s_csel--; }
    else if (e.key == K_DOT || e.nav == N_DOWN) { if (s_csel + 1 < n) s_csel++; }
    else if (e.key == K_ENTER || e.nav == N_RIGHT) open_city(s_csel);
    else if ((e.key == K_GRAVE || e.key == K_TAB) && s_pack_id) s_mode = MAP;
}

// ---------------------------------------------------------------- the loop
static void input_task(void *)
{
    for (;;) { kbd::poll(); vTaskDelay(pdMS_TO_TICKS(5)); }
}

static void before_home() { save_prefs(); }

// ---------------------------------------------------------------- the CYD's touch: what's open, and what a tap asks
static uint32_t s_list_hash;
static void send_list(bool force)
{
    static uint8_t m[ML_MAX];
    int k = 0;
    uint8_t kind = s_mode == CITIES ? LK_CITIES : s_mode == SEARCH ? LK_SEARCH : LK_NONE;
    int n = 0, first = 0, sel = 0;
    if (kind == LK_CITIES) {
        n = (int)s_cities.size(), sel = s_csel;
        first = sel > 10 ? sel - 10 : 0;
        if (n - first > 20) n = first + 20;
    } else if (kind == LK_SEARCH) n = s_nres > 12 ? 12 : s_nres, sel = s_rsel;
    m[k++] = kind;
    m[k++] = (uint8_t)sel;
    m[k++] = (uint8_t)first;
    m[k++] = (uint8_t)(n - first);
    m[k++] = (uint8_t)((kind == LK_CITIES && s_pack_id ? LF_BACK : 0) | (kind == LK_SEARCH && s_search_due ? LF_BUSY : 0));
    auto put = [&](const char *t, int cap) {
        int a = (int)strlen(t);
        if (a > cap) a = cap;
        if (k + 1 + a > (int)sizeof m) a = (int)sizeof m - k - 1;
        m[k++] = (uint8_t)a;
        memcpy(m + k, t, a);
        k += a;
    };
    put(kind == LK_SEARCH ? s_query : "", 60);
    char d[48];
    for (int i = first; i < n && k < (int)sizeof m - 90; i++) {
        if (kind == LK_CITIES) {
            const pack::City &c = s_cities[i];
            snprintf(d, sizeof d, "%s%s%.0f MB", c.region.c_str(), c.region.empty() ? "" : ", ", c.bytes / 1048576.0);
            put(c.name.c_str(), 43);
            put(d, 39);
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
        case DO_SEARCH: if (s_mode == MAP && s_pack_id) start_search(0); break;
        case DO_CITIES: if (s_mode == MAP || s_mode == SEARCH) { if (s_mode == SEARCH) end_search(false); s_mode = CITIES; save_prefs(); } break;
        case DO_PICK:
            if (d.n < 1) break;
            if (s_mode == CITIES && d.a[0] < s_cities.size()) { s_csel = d.a[0]; open_city(s_csel); }
            else if (s_mode == SEARCH && d.a[0] < s_nres) { s_rsel = d.a[0]; end_search(true); }
            break;
        case DO_BACK:
            if (s_mode == SEARCH) end_search(false);
            else if (s_mode == CITIES && s_pack_id) s_mode = MAP;
            break;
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
        }
        send_list(false);   // cities or search open: the CYD shows them to tap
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
}
