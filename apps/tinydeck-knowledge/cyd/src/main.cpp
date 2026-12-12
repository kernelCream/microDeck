// MicroKnowledge, the CYD: the big screen. The Cardputer sends a document (Markdown) or the home
// dashboard; this side keeps it, lays it out, scrolls it, lets you tap links and says what's on show.
// The work is in shared/kn_cyd.h (the PC simulation runs the same code); here are the board and loop.
#include "tdk_return_cyd.h"
#include "lgfx_cyd.h"
#include "kn_cyd.h"

static Screen screen(320, 240, 24);
static kcyd::Cyd cyd;

static void send(uint8_t type, const void *p, int n)
{
    uint8_t buf[KL_MAX + 8];
    if (n > KL_MAX) return;
    Serial.write(buf, kl_frame(buf, type, p, n));
}

static void poll_link()
{
    static kl_parser_t ps;
    cyd.now = millis();
    while (Serial.available()) {
        uint8_t c = (uint8_t)Serial.read(), type;
        tdk_home_feed(c);
        const uint8_t *p;
        int len;
        if (kl_feed(&ps, c, &type, &p, &len)) cyd.frame(type, p, len);
    }
}

void setup()
{
    setCpuFrequencyMhz(240);
    Serial.setRxBufferSize(16384);
    Serial.begin(KL_BAUD);
    pinMode(T_CLK, OUTPUT); pinMode(T_MOSI, OUTPUT); pinMode(T_CS, OUTPUT); pinMode(T_MISO, INPUT); pinMode(T_IRQ, INPUT);
    digitalWrite(T_CS, HIGH);
    prefs.begin("groove", true);   // the touch calibration TinyDeck stored on this CYD
    calOk = prefs.getBytes("cal", cal, sizeof cal) == sizeof cal;
    prefs.end();
    tft.init();
    tft.setRotation(3);
    tft.setBrightness(170);
    pickDisplaySpeed();
    screen.begin(&tft);
    // the document and its lines live on the heap (too big for static RAM)
    static const int NLINES = 2400;
    char *buf = (char *)malloc(KL_DOC_MAX);
    kmd::Line *lines = (kmd::Line *)malloc(sizeof(kmd::Line) * NLINES);
    cyd.now = millis();
    cyd.begin(buf, buf ? KL_DOC_MAX : 0, lines, lines ? NLINES : 0, send);
}

void loop()
{
    static uint32_t last = millis(), last_draw;
    static uint8_t bright;
    poll_link();
    int x, y;
    bool d = touchXY(&x, &y);
    cyd.now = millis();
    cyd.touch(d, x, y);
    poll_link();
    uint32_t now = millis();
    float dt = (now - last) / 1000.0f;
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    cyd.now = now;
    if (!cyd.have_state && now - cyd.req_at > 800) { cyd.req_at = now | 1; send(KL_REQ, nullptr, 0); }
    bool moving = cyd.tick(dt);
    if (cyd.st.bright != bright && cyd.st.bright) { bright = cyd.st.bright; tft.setBrightness(bright); }
    if (cyd.ready() && (cyd.dirty || now - last_draw > 1000)) {
        cyd.dirty = false;
        last_draw = now;
        screen.render([&](Gfx &g) { cyd.draw(g); }, 0, 240, false);
    }
    delay(moving || d ? 1 : 5);
}
