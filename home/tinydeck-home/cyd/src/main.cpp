// TinyDeck Home, the CYD: the big screen and touch of the TinyDeck's home and tools. It draws its own
// view of whatever page the Cardputer is on (no pixels cross the wire), sends touches back, lends its
// radios, and switches itself into the other firmwares' CYD sides when asked.
#include "lgfx_cyd.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "link.h"
#include "view_cyd.h"
#include "vtdraw.h"
#include "radio.h"
#include "view_sys.h"
#include "view_saver.h"

// System (sys_cyd.cpp)
extern SysBoard g_sysb;
extern uint32_t g_cyd_rx, g_cyd_tx, g_cyd_frames_in, g_cyd_link_errors, g_cyd_ui_frames, g_cyd_ui_busy_us, g_display_hz;
void sys_cyd_start();
void sys_cyd_tick(bool active);

namespace F2 = lgfx::fonts;
static Screen screen(320, 240, 24);
static Status S;
static CydData D;
static CydHomeAnim homeAnim;
static float launchT = 0;
static int launchApp = -1;
static bool haveStatus = false;
static uint32_t lastHeard = 0;

// ---------------------------------------------------------------- the link
void radio_send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[LINK_MAX + 8];
    int len = link_frame(buf, type, p, n);
    Serial.write(buf, len);
    g_cyd_tx += len;
}
static void send(uint8_t type, const void *p, int n) { radio_send(type, p, n); }
static void touchMsg(uint8_t action, uint8_t index)
{
    uint8_t m[3] = {D.page.page, action, index};
    send(L_TOUCH, m, 3);
}

// the SSH terminal (allocated only while it's on show)
static vt::Term *term;
static vt::Palette pal;
static void term_reply(void *, const char *, size_t) {}

static void switch_to(int app)
{
    const char *slot = app >= 0 && app < A_COUNT ? APPS[app].cyd_slot : nullptr;
    const esp_partition_t *p = slot ? esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, slot) : nullptr;
    uint8_t a = (uint8_t)app;
    send(L_LAUNCH_OK, &a, 1);
    Serial.flush();
    if (!p) return;   // no CYD side for it: stay here (the Cardputer app runs alone)
    uint8_t magic = 0;
    esp_partition_read(p, 0, &magic, 1);
    if (magic != 0xE9) return;
    esp_ota_set_boot_partition(p);
    delay(30);
    ESP.restart();
}

// ---------------------------------------------------------------- an SD-card app's CYD half, over the link
// into the "sd" slot. Answers L_SD_ACK after every 4 KB written (and if anything arrives out of order).
static esp_ota_handle_t sdOta;
static const esp_partition_t *sdPart;
static uint32_t sdSize, sdCrc, sdOff;   // sdOff: written to flash so far
static bool sdOpen;
// Each 4 KB block is gathered in RAM and written only once it is whole: writing flash stops
// interrupts for a moment, and a UART that is receiving then overflows. The Cardputer sends the next
// block only after the answer, so the line is quiet while flash is written.
static uint8_t sdBuf[4096];
static uint32_t sdBufLen;
static void sdAck(uint8_t st, uint32_t off)
{
    uint8_t m[5] = {st, (uint8_t)off, (uint8_t)(off >> 8), (uint8_t)(off >> 16), (uint8_t)(off >> 24)};
    send(L_SD_ACK, m, 5);
}
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static void sdMessage(uint8_t type, const uint8_t *p, int len)
{
    if (type == L_SD_BEGIN && len >= 8) {
        uint32_t size = rd32(p), crc = rd32(p + 4);
        sdPart = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, "sd");
        if (!sdPart) { sdAck(SD_FAIL, 0); return; }
        if (size > sdPart->size) { sdAck(SD_FAIL, 1); return; }
        // already there?
        prefs.begin("sdapps", true);
        uint32_t hs = prefs.getUInt("size", 0), hc = prefs.getUInt("crc", 0);
        prefs.end();
        uint8_t magic = 0;
        esp_partition_read(sdPart, 0, &magic, 1);
        if (hs == size && hc == crc && magic == 0xE9) { sdAck(SD_HAVE, size); return; }
        if (sdOpen) { esp_ota_abort(sdOta); sdOpen = false; }
        if (esp_ota_begin(sdPart, size, &sdOta) != ESP_OK) { sdAck(SD_FAIL, 0); return; }
        sdOpen = true;
        sdSize = size; sdCrc = crc; sdOff = 0; sdBufLen = 0;
        sdAck(SD_READY, 0);
    } else if (type == L_SD_DATA && len > 4) {
        if (!sdOpen) { sdAck(SD_FAIL, 0); return; }
        uint32_t off = rd32(p);
        int n = len - 4;
        uint32_t want = sdOff + sdBufLen;
        if (off != want) {
            if (off > want) sdAck(SD_RESYNC, want);   // something was lost: from there again
            return;                                   // (an old piece sent twice: ignored)
        }
        if (sdBufLen + n > sizeof sdBuf) { sdBufLen = 0; sdAck(SD_RESYNC, sdOff); return; }
        memcpy(sdBuf + sdBufLen, p + 4, n);
        sdBufLen += n;
        if (sdBufLen == sizeof sdBuf || sdOff + sdBufLen >= sdSize) {
            if (esp_ota_write(sdOta, sdBuf, sdBufLen) != ESP_OK) { esp_ota_abort(sdOta); sdOpen = false; sdAck(SD_FAIL, sdOff); return; }
            sdOff += sdBufLen;
            sdBufLen = 0;
            sdAck(SD_READY, sdOff);
        }
    } else if (type == L_SD_END) {
        if (!sdOpen) { sdAck(sdOff == sdSize && sdSize ? SD_DONE : SD_FAIL, sdOff); return; }
        sdOpen = false;
        bool ok = sdOff == sdSize && esp_ota_end(sdOta) == ESP_OK;
        if (ok) {
            prefs.begin("sdapps", false);
            prefs.putUInt("size", sdSize);
            prefs.putUInt("crc", sdCrc);
            prefs.end();
        }
        sdAck(ok ? SD_DONE : SD_FAIL, sdOff);
    }
}

static void onMessage(uint8_t type, const uint8_t *p, int len)
{
    if (type == L_SD_BEGIN || type == L_SD_DATA || type == L_SD_END) { lastHeard = millis(); sdMessage(type, p, len); return; }
    lastHeard = millis();
    switch (type) {
        case L_HELLO: break;
        case L_STATUS:
            if (len >= (int)sizeof(Status)) {
                ChipInfo mine = S.cyd;
                memcpy(&S, p, sizeof S);
                S.cyd = mine;
                haveStatus = true;
                tft.setBrightness((uint8_t)(S.brightness_cyd * 255 / 100));
                // the System page's history
                int i = D.hist_n % 90;
                const ChipInfo *ci[2] = {&S.cp, &S.cyd};
                for (int c = 0; c < 2; c++) {
                    D.cpu_hist[c][0][i] = ci[c]->cpu[0];
                    D.cpu_hist[c][1][i] = ci[c]->cpu[1];
                    D.heap_hist[c][i] = (uint16_t)(ci[c]->heap / 1024);
                    D.temp_hist[c][i] = ci[c]->temp_c10;
                }
                D.hist_n++;
            }
            break;
        case L_PAGE:
            if (len >= (int)sizeof(PageMsg)) {
                PageMsg m;
                memcpy(&m, p, sizeof m);
                if (m.page != D.page.page) {
                    if (m.page == P_SSH && !term) {
                        term = new vt::Term();
                        if (term) { term->init(27, 64); term->reply = term_reply; }
                    } else if (m.page != P_SSH && term) { delete term; term = nullptr; }
                    if (m.page == P_LAUNCH) launchT = 0;
                }
                D.page = m;
                if (m.page == P_LAUNCH) launchApp = m.sel;
            }
            break;
        case L_MENU: menu_unpack(D.menu, p, len); break;
        case L_TOAST:
            if (len >= 2) {
                D.toast_kind = p[0];
                D.toast_t = p[1] / 10.0f;
                snprintf(D.toast, sizeof D.toast, "%.*s", len - 2 < 63 ? len - 2 : 63, (const char *)p + 2);
            }
            break;
        case L_APS:
            if (len >= 2) {
                int first = p[0], total = p[1], n = (len - 2) / sizeof(WifiAp);
                for (int i = 0; i < n && first + i < 40; i++) memcpy(&D.aps[first + i], p + 2 + i * sizeof(WifiAp), sizeof(WifiAp));
                D.naps = total < 40 ? total : 40;
            }
            break;
        case L_CHAN:
            if (len >= 1 + (int)sizeof(ChanStats) && p[0] >= 1 && p[0] <= 14) {
                int ch = p[0];
                memcpy(&D.chan[ch], p + 1, sizeof(ChanStats));
                memmove(D.hist[ch], D.hist[ch] + 1, sizeof(uint16_t) * 59);
                D.hist[ch][59] = D.chan[ch].mgmt + D.chan[ch].data + D.chan[ch].ctrl;
            }
            break;
        case L_BLE:
            if (len >= 2) {
                int first = p[0], total = p[1], n = (len - 2) / sizeof(BleDev);
                for (int i = 0; i < n && first + i < 40; i++) memcpy(&D.ble[first + i], p + 2 + i * sizeof(BleDev), sizeof(BleDev));
                D.nble = total < 40 ? total : 40;
            }
            break;
        case L_ALERT:
            if (len >= 9) {
                memmove(&D.alerts[1], &D.alerts[0], sizeof(D.alerts[0]) * 7);
                auto &a = D.alerts[0];
                a.kind = p[0], a.ch = p[1], a.rssi = (int8_t)p[2];
                memcpy(a.bssid, p + 3, 6);
                snprintf(a.text, sizeof a.text, "%.*s", len - 9 < 47 ? len - 9 : 47, (const char *)p + 9);
                if (D.nalerts < 8) D.nalerts++;
            }
            break;
        case L_LEVEL:
            if (len >= 10) { memcpy(&D.pitch, p, 4); memcpy(&D.roll, p + 4, 4); D.level_hold = p[8]; D.level_edge = p[9]; }
            break;
        case L_IRKEY:
            if (len >= 3) {
                D.ir_brand = p[0];
                if (p[1] != 0xFF && (p[1] != D.ir_sent || len > 3)) D.ir_flash = 0.6f;
                D.ir_sent = p[1] == 0xFF ? -1 : p[1];
                D.ir_ok = p[2];
                snprintf(D.ir_brand_name, sizeof D.ir_brand_name, "%.*s", len - 3 < 23 ? len - 3 : 23, (const char *)p + 3);
            }
            break;
        case L_TEXT:
            if (len >= 1) {
                D.text_first = p[0];
                snprintf(D.text, sizeof D.text, "%.*s", len - 1 < 511 ? len - 1 : 511, (const char *)p + 1);
            }
            break;
        case L_TERM: if (term) term->feed((const char *)p, len); break;
        case L_RADIO: if (len >= (int)sizeof(RadioCmd)) radio_cmd(p[0], p[1], p[2]); break;
        case L_LAUNCH: if (len >= 1) switch_to(p[0]); break;
        case L_SYS: sys_receive(g_sysb, CHIP_CP, p, len); break;
        default: break;
    }
}

static void pollLink()
{
    static link_parser_t ps;
    while (Serial.available()) {
        uint8_t type;
        const uint8_t *p;
        int len;
        g_cyd_rx++;
        if (link_feed(&ps, (uint8_t)Serial.read(), &type, &p, &len)) { g_cyd_frames_in++; onMessage(type, p, len); }
    }
    g_cyd_link_errors = ps.errors;
}

// ---------------------------------------------------------------- touch: what a tap means on each page
static void onTap(int x, int y)
{
    uint8_t pg = D.page.page;
    // the header's back chevron (every page but home)
    if (pg != P_HOME && pg != P_LAUNCH && y < 44 && x < 60) {
        if (pg == P_IR && x > 24) {} else { touchMsg(TA_BACK, 0); return; }
    }
    switch (pg) {
        case P_HOME: {
            const int STEP = dock_step(), x0 = dock_x0();
            if (y > DOCK_Y - 18) {
                int i = (x - x0 + STEP / 2) / STEP;
                if (x >= x0 - STEP / 2 && i >= 0 && i < A_COUNT) touchMsg(i == D.page.sel ? TA_OK : TA_SELECT, (uint8_t)i);
            } else if (y > 80 && y < 190) touchMsg(TA_OK, D.page.sel);   // the big tile or its name
            break;
        }
        case P_MENU: {
            const int Y0 = 56, RH = 29, ROWS = 6;
            int top = D.menu.sel - 1 > 0 ? D.menu.sel - 1 : 0;
            if (top > D.menu.n - ROWS) top = D.menu.n - ROWS > 0 ? D.menu.n - ROWS : 0;
            int r = (y - Y0) / RH;
            if (y >= Y0 && r < ROWS && top + r < D.menu.n) {
                int i = top + r;
                // a tap on the right part of a row with a value steps it
                if (D.menu.items[i].value[0] && x > 250 && D.menu.items[i].value[0] != '\x01' && D.menu.items[i].value[0] != '\x02') touchMsg(TA_RIGHT, (uint8_t)i);
                else touchMsg(TA_OK, (uint8_t)i);
            }
            break;
        }
        case P_IR:
            if (y < 44) touchMsg(x < 180 ? TA_LEFT : TA_RIGHT, 0);
            for (int i = 0; i < IR_NPAD; i++) {
                const IrBtn &b = IR_PAD[i];
                if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) { touchMsg(TA_BUTTON, (uint8_t)b.id); break; }
            }
            break;
        case P_WIFI_SCAN: case P_BLE: {
            const int Y0 = pg == P_BLE ? 52 : 52, RH = pg == P_BLE ? 23 : 26;
            int top = pg == P_BLE ? (D.page.sel > 6 ? D.page.sel - 6 : 0) : (D.page.sel > 5 ? D.page.sel - 5 : 0);
            if (pg == P_BLE && x < 184) break;
            int r = (y - Y0) / RH;
            if (y >= Y0 && r >= 0) touchMsg(TA_OK, (uint8_t)(top + r));
            break;
        }
        case P_SYSMON:
            // the tab strip
            if (y >= 48 && y < 72) {
                int i = (x - (160 - SYS_TABS * 25)) / 50;
                if (i >= 0 && i < SYS_TABS) touchMsg(TA_SELECT, (uint8_t)i);
            } else if (y >= 72) touchMsg(TA_OK, 0);
            break;
        default: touchMsg(TA_OK, 0); break;
    }
}

static void pollTouch()
{
    static bool down = false;
    static int sx, sy;
    static uint32_t t0;
    int x, y;
    bool d = touchXY(&x, &y);
    if (d && !down) { sx = x, sy = y, t0 = millis(); }
    if (!d && down) {
        // a swipe to the right goes back; a short tap is a tap
        if (millis() - t0 < 600) onTap(sx, sy);
    }
    if (d && down && x - sx > 90 && abs(y - sy) < 40 && D.page.page != P_HOME) { touchMsg(TA_BACK, 0); down = false; sx = x; return; }
    down = d;
}

// ---------------------------------------------------------------- drawing
static void draw(Gfx &g)
{
    uint8_t pg = D.page.page;
    int icon = -1;
    uint16_t acc = th::ACCENTS[S.accent % 6];
    switch (pg) {
        case P_HOME: cyd_draw_home(g, S, D.page.sel < A_COUNT ? D.page.sel : 0, homeAnim); break;
        case P_LAUNCH: cyd_draw_launch(g, launchApp, launchT); break;
        case P_MENU: {
            // the menu's tool: guess it from the title so its colour and icon show
            for (int i = 0; i < A_COUNT; i++) if (!strncmp(D.menu.title, APPS[i].name, strlen(APPS[i].name))) { icon = APPS[i].icon; acc = APPS[i].accent; }
            if (icon < 0) icon = I_GEAR;
            cyd_draw_menu(g, S, D.menu, D.menu_hl, acc, icon, D.t);
            break;
        }
        case P_WIFI_SCAN: cyd_draw_aps(g, S, D, APPS[A_WIFI].accent); break;
        case P_WIFI_CHAN: cyd_draw_channels(g, S, D, APPS[A_WIFI].accent); break;
        case P_WIFI_MON: cyd_draw_monitor(g, S, D, APPS[A_WIFI].accent); break;
        case P_WIFI_ALERT: cyd_draw_alerts(g, S, D, APPS[A_WIFI].accent); break;
        case P_BLE: case P_BT_CLASSIC: cyd_draw_ble(g, S, D, APPS[A_BLE].accent); break;
        case P_BLE_FIND: cyd_draw_finder(g, S, D, APPS[A_BLE].accent); break;
        case P_IR: cyd_draw_ir(g, S, D, APPS[A_IR].accent); break;
        case P_LEVEL: cyd_draw_level(g, S, D, APPS[A_LEVEL].accent); break;
        case P_SAVER: cyd_draw_saver(g, S); break;
        case P_SYSMON: cyd_draw_sys(g, S, g_sysb, D.page.sel, APPS[A_SYSMON].accent); break;
        case P_TEXT:
            if (D.text[0] == '#') cyd_draw_text(g, S, D, acc, I_GEAR);
            else cyd_draw_input(g, S, D, acc);
            break;
        case P_SSH: {
            acc = APPS[A_SSH].accent;
            g.fill(0, 0, 320, 240, 0);
            g.fill(0, 0, 320, 16, th::CARD);
            g.text(6, 8, D.page.title[0] ? D.page.title : "SSH", th::f_small(), acc, lgfx::middle_left);
            char hm[8];
            fmt_clock(S, hm, sizeof hm, nullptr, 0);
            g.text(314, 8, hm, th::f_small(), th::DIM, lgfx::middle_right);
            if (!term) break;
            static uint16_t row[320 * 8];
            const TermFont &f = f5x8;
            for (int r = 0; r < term->rows; r++) {
                int y = 18 + r * f.h;
                if (!g.rows(y, f.h)) continue;
                vt::draw_row(*term, r, f, pal, row, 320, 0, term->cols, (r == term->y && term->cursor_on && fmodf(D.t, 1) < 0.6f) ? term->x : -1, true);
                g.image(0, y, 320, f.h, row);
            }
            break;
        }
        default: g.fill(0, 0, 320, 240, th::BG); break;
    }
    cyd_draw_toast(g, D);
}

static void waiting()
{
    static float t = 0;
    t += 0.05f;
    screen.render([&](Gfx &g) {
        cyd_background(g, th::ACCENTS[0], t, 160, 100);
        g.text(160, 96, "TinyDeck", th::f_huge(), th::TEXT, lgfx::middle_center);
        g.text(160, 136, "waiting for the Cardputer...", th::f_body(), th::DIM, lgfx::middle_center);
    }, 0, 240, false);
}

void setup()
{
    setCpuFrequencyMhz(240);
    Serial.setRxBufferSize(8192);
    Serial.begin(LINK_BAUD);
    pinMode(T_CLK, OUTPUT); pinMode(T_MOSI, OUTPUT); pinMode(T_CS, OUTPUT); pinMode(T_MISO, INPUT); pinMode(T_IRQ, INPUT);
    digitalWrite(T_CS, HIGH);
    prefs.begin("groove", true);   // the touch calibration TinyDeck Groove stored (same CYD)
    calOk = prefs.getBytes("cal", cal, sizeof cal) == sizeof cal;
    prefs.end();
    tft.init();
    tft.setRotation(3);
    tft.setBrightness(180);
    pickDisplaySpeed();
    g_display_hz = displayHz;
    sys_cyd_start();
    screen.begin(&tft);
    pal.init(0xd8d8d8, 0x000000, 0x9a7cff);
    memset(&S, 0, sizeof S);
    S.cp.temp_c10 = S.cyd.temp_c10 = -1000;
    S.battery = -1;
}

void loop()
{
    static uint32_t lastFrame = millis(), lastReq = 0, lastStat = 0, frames = 0, busyUs = 0;
    pollLink();
    uint32_t now = millis();
    if (!haveStatus || now - lastHeard > 4000) {
        if (now - lastReq > 500) { lastReq = now; send(L_REQ, nullptr, 0); }
        waiting();
        delay(30);
        return;
    }
    pollTouch();
    radio_poll();
    float dt = (now - lastFrame) / 1000.0f;
    lastFrame = now;
    if (dt > 0.1f) dt = 0.1f;
    D.t += dt;
    homeAnim.t += dt;
    homeAnim.pos = th::approach(homeAnim.pos, (float)D.page.sel, 12, dt);
    D.menu_hl = th::approach(D.menu_hl, (float)D.menu.sel, 20, dt);
    if (D.toast_t > 0) D.toast_t -= dt;
    if (D.ir_flash > 0) D.ir_flash -= dt;
    launchT += dt;
    // the screensaver's clock: drawn again only when the minute, the battery or a toast changes
    static uint32_t saverSig;
    static bool saverDrawn, saverToast;
    bool saver = D.page.page == P_SAVER, skip = false;
    if (saver) {
        uint32_t sig = saver::signature(S);
        skip = saverDrawn && sig == saverSig && D.toast_t <= 0 && !saverToast;
        saverSig = sig;
        saverToast = D.toast_t > 0;
    }
    saverDrawn = saver;
    uint32_t t0 = micros();
    if (!skip) screen.render(draw, 0, 240, false);
    uint32_t took = micros() - t0;
    busyUs += took;
    g_cyd_ui_busy_us += took;
    g_cyd_ui_frames++;
    frames++;
    sys_cyd_tick(D.page.page == P_SYSMON);
    // our vital signs, once a second
    if (now - lastStat >= 1000) {
        ChipInfo ci = {};
        uint32_t el = now - lastStat;
        int busy = (int)(busyUs / 10 / (el ? el : 1));
        ci.cpu[1] = (uint8_t)(busy > 100 ? 100 : busy);
        ci.cpu[0] = 0;
        ci.heap = ESP.getFreeHeap();
        ci.heap_min = ESP.getMinFreeHeap();
        ci.temp_c10 = (int16_t)(temperatureRead() * 10);
        ci.uptime_s = now / 1000;
        ci.fps = (uint16_t)(frames * 1000 / (el ? el : 1));
        S.cyd = ci;
        send(L_YSTAT, &ci, sizeof ci);
        lastStat = now;
        frames = 0;
        busyUs = 0;
    }
    // smooth while things move, gentle otherwise (the home background drifts slowly)
    bool moving = fabsf(homeAnim.pos - D.page.sel) > 0.01f || fabsf(D.menu_hl - D.menu.sel) > 0.01f || D.toast_t > 0 || D.ir_flash > 0 ||
                  D.page.page == P_LAUNCH || D.page.page == P_BLE || D.page.page == P_LEVEL || D.page.page == P_TEXT || D.page.page == P_SSH;
    // idle on the home screen: get the icons the next move will need ready now
    if (!moving && D.page.page == P_HOME && D.page.sel < A_COUNT) cyd_home_prewarm(D.page.sel);
    delay(moving ? 1 : 25);
}
