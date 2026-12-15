// TinyDeck Etsy, the CYD side: the shop to touch. The tabs along the bottom (To ship, Shipped, Payouts as
// lists to tap; Account, Instagram as their dashboards), an order in full with previous / next, the
// documents, the tools as a grid, Wi-Fi networks to tap, and a menu (sync, refresh, tools, Wi-Fi, info,
// help, brightness). Drag to scroll (it glides on when let go), swipe right to go back, swipe across the
// tabs. The Cardputer runs the app: it sends what is on show, the panel and the list's rows; this side
// draws them and sends back keys and taps (shared/etsy_link.h). While the Cardputer scrolls its own view
// of a panel, this one follows.
// -DCYD_S3, the CYD-S3: capacitive touch, the link on IO43/44 either way round, each frame drawn whole
// and sent at once. Without it, the classic CYD: XPT2046 touch, drawn in 40-row bands, two buffers taking
// turns with DMA, only the bands that changed sent.
#include "tdk_return_cyd.h"
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Preferences.h>
#include "etsy_link.h"
#include "etsy_view.h"

using namespace etv;

// The CYD is powered from the Cardputer's 5 V, which sags while the Cardputer's Wi-Fi transmits:
// a modest backlight keeps the draw down.
constexpr uint8_t BRIGHT = 150, DIMMED = 14;

#ifdef CYD_S3
#include "cyd_s3_board.h"
static cyds3::Device tft;
static cyds3::Link s3link;   // the link's two pins, whichever way round they are
static bool touchXY(int *x, int *y)
{
    cyds3::Touch t = cyds3::read_touch(tft);
    if (!t.n) return false;
    *x = t.x[0], *y = t.y[0];
    return true;
}
#else
class LGFX : public lgfx::LGFX_Device {
    lgfx::Panel_ILI9341 panel;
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
        b.pin_sclk = 14;
        b.pin_mosi = 13;
        b.pin_miso = 12;
        b.pin_dc = 2;
        bus.config(b);
        panel.setBus(&bus);
        auto p = panel.config();
        p.pin_cs = 15;
        p.pin_rst = -1;
        p.pin_busy = -1;
        p.panel_width = 240;
        p.panel_height = 320;
        p.readable = true;
        p.invert = false;
        p.rgb_order = false;
        p.bus_shared = false;
        panel.config(p);
        auto l = light.config();
        l.pin_bl = 21;
        l.invert = false;
        l.freq = 12000;
        l.pwm_channel = 7;
        light.config(l);
        panel.setLight(&light);
        setPanel(&panel);
    }
};
static LGFX tft;

// ---------------------------------------------------------------- touch (XPT2046 on its own pins)
static Preferences prefs;
static float cal[6];
static bool calOk;
constexpr int T_CLK = 25, T_MOSI = 32, T_MISO = 39, T_CS = 33, T_IRQ = 36;
static int xpt(uint8_t cmd)
{
    digitalWrite(T_CS, LOW);
    for (int i = 7; i >= 0; i--) {
        digitalWrite(T_MOSI, (cmd >> i) & 1);
        digitalWrite(T_CLK, HIGH); delayMicroseconds(1);
        digitalWrite(T_CLK, LOW); delayMicroseconds(1);
    }
    uint32_t v = 0;
    for (int i = 0; i < 16; i++) {
        digitalWrite(T_CLK, HIGH); delayMicroseconds(1);
        v = v << 1 | digitalRead(T_MISO);
        digitalWrite(T_CLK, LOW); delayMicroseconds(1);
    }
    digitalWrite(T_CS, HIGH);
    if (v & 0x8000) return -1;
    return (v >> 3) & 0xFFF;
}
static bool touchXY(int *x, int *y)
{
    static uint32_t lastDown;
    static int px, py;
    int z1 = xpt(0xB0), z2 = xpt(0xC0);
    int z = (z1 > 0 && z2 >= 0) ? z1 + 4095 - z2 : 0;
    if (z > 350) {
        xpt(0xD0);
        int rx = xpt(0xD0);
        xpt(0x90);
        int ry = xpt(0x90);
        if (rx > 0 && ry > 0 && rx < 4095 && ry < 4095) { px = rx; py = ry; lastDown = millis(); }
    }
    xpt(0x80);
    if (!lastDown || millis() - lastDown > 50) return false;
    if (!calOk) { *x = W / 2; *y = (int)(py * H / 4096); return true; }   // no calibration: rough is enough to scroll
    *x = constrain((int)(cal[0] * px + cal[1] * py + cal[2]), 0, W - 1);
    *y = constrain((int)(cal[3] * px + cal[4] * py + cal[5]), 0, H - 1);
    return true;
}
#endif

// ---------------------------------------------------------------- what the Cardputer said
static View view;                 // the panel
static Status status;
static List list;                 // the list on show (a window of it)
static EtView ev;
static bool haveView;
static Panel incoming;            // a panel arriving
static int inRev = -1, inCount = 0;
static bool inBad;
static bool dirty = true;         // something to draw
static bool relayout;
static int driven = -1;           // the Cardputer's scroll position (thousandths), -1 when it isn't driving
static float scrollY, scrollTo;   // the panel's body, pixels
static float lscroll, lscrollTo;  // the list, pixels
static float vel, fling;          // a drag's speed, and the glide after it (px/s)
static bool dragging;
static uint32_t lastHeard, lastReq;

// this screen's own state
static int pressed = C_NONE, pressedRow = -1;   // under a finger
static int openWant = -1;                       // an order tapped: lit until the Cardputer has it open
static uint32_t openAt, wantAt;
static bool menu;

static void send(uint8_t type, const void *p, int n)
{
    uint8_t buf[16];
    int len = et_frame(buf, type, p, n);
    Serial.write(buf, len);
}
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }
static void sendKey(uint8_t k) { send(ET_KEY, &k, 1); }
static void send3(uint8_t type, uint8_t a, int b)
{
    uint8_t m[3] = {a, (uint8_t)b, (uint8_t)(b >> 8)};
    send(type, m, 3);
}

static LGFX_Sprite meas;          // for measuring text while laying out

static Ui ui()
{
    Ui u;
    u.linked = view.have || haveView;
    u.haveView = haveView;
    u.v = ev;
    u.st = status;
    u.panel = &view;
    u.list = &list;
    u.scroll = scrollY;
    u.lscroll = lscroll;
    u.pressed = pressed;
    u.pressedRow = pressedRow >= 0 ? pressedRow : openWant;
    u.menu = menu;
    return u;
}

// the list this page shows, RK_NONE for none
static uint8_t listKind(const EtView &v)
{
    switch (v.screen) {
        case EV_LIST: return v.tab <= RK_PAYOUTS ? v.tab : RK_NONE;
        case EV_WIFI_SCAN: return RK_WIFI;
        case EV_TOOLS: return RK_TOOLS;
        default: return RK_NONE;
    }
}

static void clampScroll()
{
    Ui u = ui();
    scrollTo = constrain(scrollTo, 0.0f, (float)view.maxScroll(bodyHeight(u)));
    lscrollTo = constrain(lscrollTo, 0.0f, (float)listMaxScroll(u, ev.count));
}

// the pick in view (the Cardputer's keys moved it)
static void revealSel()
{
    Ui u = ui();
    float top = (float)(ev.sel * ROW_H), vh = (float)(listBottom(u) - listTop(u));
    if (top < lscrollTo) lscrollTo = top;
    if (top + ROW_H > lscrollTo + vh) lscrollTo = top + ROW_H - vh + 6;
    clampScroll();
}

static void onView(const EtView &v)
{
    bool other = !haveView || v.screen != ev.screen || v.tab != ev.tab;
    bool moved = v.sel != ev.sel;
    if (memcmp(&v, &ev, sizeof v)) dirty = true;
    ev = v;
    haveView = true;
    if (other) {
        menu = false;
        lscroll = lscrollTo = 0;
        fling = 0;
        if (v.screen == EV_DETAIL || v.screen == EV_DOC || v.screen == EV_TOOL || v.screen == EV_WIFI_PASS) openWant = -1;   // it opened
    }
    if (other || moved) { revealSel(); if (other) lscroll = lscrollTo; }
    clampScroll();
}

static void onFrame(uint8_t type, const uint8_t *p, int len)
{
    lastHeard = millis();
    if (type == ET_BEGIN && len >= 5) {
        inRev = rd16(p);
        inCount = rd16(p + 2);
        inBad = false;
        incoming = Panel();
        incoming.rightColor = p[4];
        const char *s = (const char *)p + 5, *end = (const char *)p + len;
        std::string *dst[3] = {&incoming.title, &incoming.sub, &incoming.right};
        for (int k = 0; k < 3 && s < end; k++) {
            size_t n = strnlen(s, end - s);
            dst[k]->assign(s, n);
            s += n + 1;
        }
    } else if (type == ET_PARA && len >= 7) {
        if (rd16(p) != inRev || inBad) return;
        if (rd16(p + 2) != incoming.paras.size()) { inBad = true; return; }
        Para a;
        a.style = p[4]; a.color = p[5]; a.indent = p[6];
        a.text.assign((const char *)p + 7, len - 7);
        incoming.paras.push_back(std::move(a));
    } else if (type == ET_END && len >= 2) {
        if (rd16(p) != inRev) return;
        if (inBad || (int)incoming.paras.size() != inCount) { send(ET_REQ, nullptr, 0); lastReq = millis(); return; }
        bool sameThing = view.have && incoming.title == view.panel.title && incoming.sub == view.panel.sub;
        view.panel = std::move(incoming);
        view.have = true;
        inRev = -1;
        relayout = true;
        if (!sameThing) scrollY = scrollTo = 0;   // something else: from the top
    } else if (type == ET_SCROLL && len >= 4) {
        uint16_t pos = rd16(p + 2);
        driven = pos == 0xFFFF ? -1 : pos;
        dirty = true;
    } else if (type == ET_STATUS && len >= (int)sizeof(EtStatus)) {
        EtStatus s;
        memcpy(&s, p, sizeof s);
        s.where[sizeof s.where - 1] = 0;
        bool dimNow = s.flags & EF_DIMMED, dimWas = status.have && (status.s.flags & EF_DIMMED);
        if (!status.have || dimNow != dimWas) tft.setBrightness(dimNow ? DIMMED : BRIGHT);
        if (!status.have || memcmp(&s, &status.s, sizeof s)) { status.s = s; status.have = true; dirty = true; }
    } else if (type == ET_VIEW && len >= (int)sizeof(EtView)) {
        EtView v;
        memcpy(&v, p, sizeof v);
        onView(v);
    } else if (type == ET_ROWS && len >= 7) {
        uint8_t kind = p[0], n = p[5], first = p[6];
        int total = rd16(p + 1), start = rd16(p + 3);
        if (first || kind != list.kind) list.clear(kind, total, start);
        list.total = total;
        const uint8_t *q = p + 7, *end = p + len;
        for (int i = 0; i < n && q + 2 <= end; i++) {
            uint8_t color = q[0], flags = q[1];
            q += 2;
            std::string s[4];
            for (int k = 0; k < 4 && q < end; k++) {
                size_t m = strnlen((const char *)q, end - q);
                s[k].assign((const char *)q, m);
                q += m + 1;
            }
            int at = start + i - list.start;
            if (at < 0 || at >= WIN) continue;
            ListRow &r = list.rows[at];
            r.have = true, r.color = color, r.flags = flags;
            r.a = s[0], r.b = s[1], r.c = s[2], r.d = s[3];
        }
        dirty = true;
    }
}

static void pollLink()
{
    static et_parser_t ps;
    int n = Serial.available();
    while (n-- > 0) {
        uint8_t c = (uint8_t)Serial.read();
        tdk_home_feed(c);
        uint8_t type;
        const uint8_t *p;
        int len;
        if (et_feed(&ps, c, &type, &p, &len)) {
#ifdef CYD_S3
            s3link.heard();
#endif
            onFrame(type, p, len);
        }
    }
}

// rows scrolled into view that aren't here: ask for the window from a little above them
static void askForRows(uint32_t now)
{
    uint8_t k = listKind(ev);
    if (k == RK_NONE || k == RK_TOOLS || list.kind != k || now - wantAt < 300) return;
    Ui u = ui();
    int first = (int)lscroll / ROW_H, last = ((int)lscroll + listBottom(u) - listTop(u)) / ROW_H;
    for (int i = first; i <= last && i < ev.count; i++)
        if (!list.at(i)) {
            wantAt = now;
            send3(ET_WANT, k, std::max(0, first - 12));
            return;
        }
}

// ---------------------------------------------------------------- drawing
#ifdef CYD_S3
static LGFX_Sprite frame;         // the whole screen, drawn then sent in one go
static uint32_t frameHash;
#else
constexpr int BAND = 40, NB = H / BAND;
static LGFX_Sprite bands[2];
static uint32_t bandHash[NB];
#endif

static uint32_t hashOf(const uint16_t *p, int n)
{
    uint32_t h = 2166136261u;
    const uint32_t *q = (const uint32_t *)p;
    for (int i = 0; i < n / 2; i++) h = (h ^ q[i]) * 16777619u;
    return h | 1;
}

static void drawAll()
{
    Ui u = ui();
#ifdef CYD_S3
    G g{frame, 0};
    draw(g, u);
    uint32_t h = hashOf((const uint16_t *)frame.getBuffer(), W * H);
    if (h != frameHash) {
        frameHash = h;
        frame.pushSprite(&tft, 0, 0);
    }
#else
    int k = 0;
    for (int b = 0; b < NB; b++) {
        LGFX_Sprite &spr = bands[k];
        tft.waitDMA();   // this buffer may still be on its way out
        G g{spr, b * BAND};
        draw(g, u);
        uint32_t h = hashOf((const uint16_t *)spr.getBuffer(), W * BAND);
        if (h == bandHash[b]) continue;
        bandHash[b] = h;
        tft.pushImageDMA(0, b * BAND, W, BAND, (lgfx::swap565_t *)spr.getBuffer());
        k ^= 1;
        pollLink();
    }
    tft.waitDMA();
#endif
}

// ---------------------------------------------------------------- touch
static void onTap(int ctl, int row)
{
    Ui u = ui();
    uint8_t p = u.page();
    if (menu) {
        menu = false;
        if (ctl >= C_MENU0 && ctl < C_MENU0 + 8 && MENU_KEYS[ctl - C_MENU0]) sendKey(MENU_KEYS[ctl - C_MENU0]);
        return;   // (a tap beside the menu just closes it)
    }
    switch (ctl) {
        case C_BACK: sendKey(KC_ESC); return;   // Esc is "back" on every screen of the Cardputer
        case C_MENU: menu = true; return;
        case C_PREV: sendKey(','); return;
        case C_NEXT: sendKey('/'); return;
        case C_HEAD: sendKey(KC_ENTER); return;
        case C_RESCAN: sendKey('r'); return;
        default: break;
    }
    if (ctl >= C_TAB0 && ctl < C_TAB0 + TAB_COUNT) { sendKey('1' + (ctl - C_TAB0)); return; }
    if (ctl >= C_BTN0 && ctl < C_BTN0 + 3) {
        int i = ctl - C_BTN0;
        if (p == P_SETUP) sendKey(i == 0 ? 'w' : i == 1 ? 't' : 'i');
        else if (p == P_PASS) sendKey(i == 0 ? KC_ENTER : KC_ESC);
        else if (p == P_TOOL) sendKey(KC_ESC);
        return;
    }
    if (row < 0) return;
    if (p == P_TOOLS) sendKey('1' + row);
    else if (p == P_WIFI) send3(ET_PICK, PK_WIFI, row);
    else if (u.listTab()) {
        send3(ET_OPEN, ev.tab, row);
        if (ev.tab <= RK_SHIPPED) openWant = row, openAt = millis();   // lit until the order is open
    }
}

static void goBack()
{
    Ui u = ui();
    if (hasBack(u)) sendKey(KC_ESC);
}

static void pollTouch()
{
    static bool down, moved, vertical;
    static int sx, sy, lx, ly, ctl, row;
    static uint32_t t0, lt, wokeAt;
    int x, y;
    bool d = touchXY(&x, &y);
    uint32_t now = millis();
    Ui u = ui();
    uint8_t p = u.page();
    bool onList = u.listTab() || p == P_WIFI;
    if (d && !down) {   // a finger down: a control, a row, or the page
        sx = lx = x, sy = ly = y, t0 = lt = now;
        moved = vertical = false;
        vel = fling = 0;
        ctl = hit(u, x, y);
        row = ctl == C_NONE ? rowAt(u, x, y) : -1;
        pressed = ctl, pressedRow = row;   // lit at once, before the Cardputer answers
        if (now - wokeAt > 1000) { wokeAt = now; sendKey(KC_TOUCHED); }   // keeps the Cardputer awake
        dirty = true;
    }
    if (d && down) {
        if (!moved && (abs(y - sy) > 8 || abs(x - sx) > 8)) {
            moved = true;
            vertical = abs(y - sy) >= abs(x - sx);
            pressed = C_NONE, pressedRow = -1;
            dirty = true;
        }
        if (moved && vertical && ctl == C_NONE && !menu) {   // drag: scroll
            dragging = true;
            if (onList) lscrollTo -= (float)(y - ly), lscroll = lscrollTo;
            else {
                driven = -1;   // the finger takes over until the Cardputer scrolls again
                scrollTo -= (float)(y - ly), scrollY = scrollTo;
            }
            clampScroll();
            if (onList) lscroll = lscrollTo;
            else scrollY = scrollTo;
            if (now > lt) vel = 0.6f * vel + 0.4f * (-(float)(y - ly) * 1000.0f / (float)(now - lt));
            dirty = true;
        }
        lx = x, ly = y, lt = now;
    }
    if (!d && down) {
        int dx = lx - sx, dy = ly - sy;
        bool across = moved && !vertical && abs(dx) > 70 && abs(dx) > 2 * abs(dy);
        if (!moved && now - t0 < 700) onTap(ctl, row);
        else if (across && !menu) {
            if (p == P_TABS) sendKey(dx < 0 ? '/' : ',');   // swipe across the tabs
            else if (dx > 0) goBack();                        // swipe right: back
        } else if (dragging && now - lt < 80) fling = vel;   // let go moving: it glides on
        dragging = false;
        pressed = C_NONE, pressedRow = -1;
        dirty = true;
    }
    down = d;
}

// ---------------------------------------------------------------- the loop
void setup()
{
#ifdef CYD_S3
    setCpuFrequencyMhz(240);
    s3link.begin(Serial, cyds3::LINK_BAUD, 8192);   // the UART connector, the way round that worked last time
    cyds3::begin(tft, BRIGHT);             // the maker's panel set-up, this panel's VCOM, the right way up
    tft.fillScreen(BG);
    frame.setColorDepth(16);
    frame.setPsram(false);
    frame.createSprite(W, H);
#else
    setCpuFrequencyMhz(160);
    Serial.setRxBufferSize(4096);
    Serial.begin(ET_BAUD);
    pinMode(T_CLK, OUTPUT); pinMode(T_MOSI, OUTPUT); pinMode(T_CS, OUTPUT); pinMode(T_MISO, INPUT); pinMode(T_IRQ, INPUT);
    digitalWrite(T_CS, HIGH);
    prefs.begin("groove", true);   // the touch calibration TinyDeck stored on this CYD, if any
    calOk = prefs.getBytes("cal", cal, sizeof cal) == sizeof cal;
    prefs.end();
    tft.init();
    tft.setRotation(3);
    tft.setBrightness(BRIGHT);
    tft.fillScreen(BG);
    for (auto &b : bands) {
        b.setColorDepth(16);
        b.setPsram(false);
        b.createSprite(W, BAND);
    }
    tft.startWrite();   // held for good (touch has its own pins)
#endif
    meas.setColorDepth(16);
    meas.createSprite(8, 8);
    send(ET_REQ, nullptr, 0);
    lastReq = millis();
}

void loop()
{
    static uint32_t last = millis();
    uint32_t now = millis();
    float dt = (now - last) / 1000.0f;
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    pollLink();
    // ask again while nothing has come (the Cardputer may have started after us)
    if ((!view.have || now - lastHeard > 4000) && now - lastReq > 1000) { send(ET_REQ, nullptr, 0); lastReq = now; }
#ifdef CYD_S3
    if (!lastHeard) s3link.try_other(Serial, cyds3::LINK_BAUD);   // nothing heard yet: maybe the wires are the other way round
#endif
    if (relayout) {
        relayout = false;
        view.layout(meas);
        clampScroll();
        dirty = true;
    }
    pollTouch();
    if (openWant >= 0 && now - openAt > 1500) { openWant = -1; dirty = true; }   // no answer: let it go
    Ui u = ui();
    if (driven >= 0 && !dragging) scrollTo = (float)view.maxScroll(bodyHeight(u)) * driven / 1000.0f;
    // the glide after a drag
    if (fling != 0 && !dragging) {
        bool onList = u.listTab() || u.page() == P_WIFI;
        float *to = onList ? &lscrollTo : &scrollTo, before = *to;
        *to += fling * dt;
        clampScroll();
        fling *= expf(-4.0f * dt);
        if (fabsf(fling) < 30 || *to == before) fling = 0;
    }
    bool moving = false;
    for (float *s : {&scrollY, &lscroll}) {
        float to = s == &scrollY ? scrollTo : lscrollTo;
        if (fabsf(to - *s) > 0.5f) {
            *s += (to - *s) * std::min(1.0f, dt * 16);
            if (fabsf(to - *s) <= 0.5f) *s = to;
            moving = dirty = true;
        }
    }
    askForRows(now);
    if (dirty) {
        dirty = false;
        drawAll();
    } else delay(5);
    if (moving || fling != 0) delay(1);
}
