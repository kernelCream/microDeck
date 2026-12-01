// TinyDeck Etsy, the CYD side: shows the panel the Cardputer sends (the selected order in full, a
// tab's dashboard, help...). Drawn in 16-row bands, two buffers taking turns with DMA; only bands
// that changed are sent. Drag to scroll a panel that doesn't fit; while the Cardputer scrolls its own
// view of the same thing, this one follows.
#include "tdk_return_cyd.h"
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Preferences.h>
#include "etsy_link.h"
#include "etsy_view.h"

using namespace etv;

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

// The CYD is powered from the Cardputer's 5 V, which sags while the Cardputer's Wi-Fi transmits:
// a modest backlight keeps the draw down.
constexpr uint8_t BRIGHT = 150, DIMMED = 14;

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

// ---------------------------------------------------------------- the link
static View view;
static Status status;
static Panel incoming;            // a panel arriving
static int inRev = -1, inCount = 0;
static bool inBad;
static uint16_t shownRev;
static bool dirty = true;         // something to draw
static bool relayout;
static int driven = -1;           // the Cardputer's scroll position (thousandths), -1 when it isn't driving
static float scrollY, scrollTo;   // pixels
static uint32_t lastHeard, lastReq;

static void send(uint8_t type, const void *p, int n)
{
    uint8_t buf[16];
    int len = et_frame(buf, type, p, n);
    Serial.write(buf, len);
}
static uint16_t rd16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

static LGFX_Sprite meas;          // for measuring text while laying out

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
        shownRev = (uint16_t)inRev;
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
        if (et_feed(&ps, c, &type, &p, &len)) onFrame(type, p, len);
    }
}

// ---------------------------------------------------------------- drawing
constexpr int BAND = 16, NB = H / BAND;
static LGFX_Sprite bands[2];
static uint32_t bandHash[NB];

static uint32_t hashOf(const uint16_t *p, int n)
{
    uint32_t h = 2166136261u;
    const uint32_t *q = (const uint32_t *)p;
    for (int i = 0; i < n / 2; i++) h = (h ^ q[i]) * 16777619u;
    return h | 1;
}

static void drawAll()
{
    int s = (int)(scrollY + 0.5f);
    int k = 0;
    for (int b = 0; b < NB; b++) {
        LGFX_Sprite &spr = bands[k];
        tft.waitDMA();   // this buffer may still be on its way out
        view.drawBand(spr, b * BAND, status, s);
        uint32_t h = hashOf((const uint16_t *)spr.getBuffer(), W * BAND);
        if (h == bandHash[b]) continue;
        bandHash[b] = h;
        tft.pushImageDMA(0, b * BAND, W, BAND, (lgfx::swap565_t *)spr.getBuffer());
        k ^= 1;
        pollLink();
    }
    tft.waitDMA();
}

// ---------------------------------------------------------------- touch: drag to scroll
static void pollTouch()
{
    static bool down;
    static int lastY;
    int tx, ty;
    if (touchXY(&tx, &ty)) {
        if (!down) { down = true; lastY = ty; return; }
        int dy = ty - lastY;
        lastY = ty;
        if (dy) {
            driven = -1;   // the finger takes over until the Cardputer scrolls again
            scrollTo = constrain(scrollTo - dy, 0.0f, (float)view.maxScroll());
            scrollY = scrollTo;
            dirty = true;
        }
    } else down = false;
}

void setup()
{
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
    meas.setColorDepth(16);
    meas.createSprite(8, 8);
    for (auto &b : bands) {
        b.setColorDepth(16);
        b.setPsram(false);
        b.createSprite(W, BAND);
    }
    tft.startWrite();   // held for good (touch has its own pins)
    send(ET_REQ, nullptr, 0);
    lastReq = millis();
}

void loop()
{
    static uint32_t last = millis();
    uint32_t now = millis();
    float dt = (now - last) / 1000.0f;
    last = now;
    pollLink();
    // ask again while nothing has come (the Cardputer may have started after us)
    if ((!view.have || now - lastHeard > 4000) && now - lastReq > 1000) { send(ET_REQ, nullptr, 0); lastReq = now; }
    if (relayout) {
        relayout = false;
        view.layout(meas);
        scrollTo = std::min(scrollTo, (float)view.maxScroll());
        dirty = true;
    }
    pollTouch();
    if (driven >= 0) scrollTo = (float)view.maxScroll() * driven / 1000.0f;
    bool moving = fabsf(scrollTo - scrollY) > 0.5f;
    if (moving) {
        scrollY += (scrollTo - scrollY) * std::min(1.0f, dt * 16);
        if (fabsf(scrollTo - scrollY) <= 0.5f) scrollY = scrollTo;
        dirty = true;
    }
    if (dirty) {
        dirty = false;
        drawAll();
    } else delay(5);
}
