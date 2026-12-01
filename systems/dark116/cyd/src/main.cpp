// dark116 OS terminal screen for the CYD (ESP32-2432S028).
//
// The Cardputer runs the OS; this board is its monitor, a real serial terminal: bytes arrive on
// UART0 at 2 Mbaud, a VT100/xterm emulator (shared/vt.cpp) keeps the screen, and dirty rows are
// redrawn with DMA. It answers the terminal reports programs ask for (DA, cursor position, size).
//
//   - The Cardputer chooses the size with the standard "CSI 8;rows;cols t"; the font is picked to fit
//     (80x30 in 4x8, 64x30 in 5x8, 53x24 in 6x10, 80x40 in 4x6, 53x18 in 6x13).
//   - Lines that scroll off are kept: drag on the screen to scroll back, or the Cardputer sends
//     "OSC 777;scroll;N". Any new output jumps back to the bottom.
//   - "OSC 777;bright;N" sets the backlight (0-100), "OSC 777;rot;0|1" flips the panel.
//   - On boot it announces itself with a DA reply so the Cardputer repaints it.
#include "tdk_return_cyd.h"
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Preferences.h>
#include "vtdraw.h"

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
static Preferences prefs;
static vt::Term term;
static vt::Palette pal;
static const TermFont *font = &f4x8;
static int xoff = 0, yoff = 0;
static constexpr int W = 320, H = 240;
static constexpr uint32_t BAUD = 2000000;

// scrollback: a ring of rows
static vt::Cell *sb = nullptr;
static int sb_cap = 0, sb_count = 0, sb_head = 0;   // head = next slot to write
static int view = 0;                                // rows scrolled back
static bool full_redraw = true;

static uint16_t *linebuf[2];
static int lb = 0;
static bool cursor_phase = true;
static uint32_t cursor_t = 0;
static int last_cur_row = -1;

static void reply(void *, const char *s, size_t n) { Serial.write((const uint8_t *)s, n); }

static void scroll_out(void *, const vt::Cell *row, int cols)
{
    if (!sb) return;
    memcpy(sb + (size_t)sb_head * vt::Term::MAXC, row, sizeof(vt::Cell) * vt::Term::MAXC);
    sb_head = (sb_head + 1) % sb_cap;
    if (sb_count < sb_cap) sb_count++;
    (void)cols;
    if (view) view = view + 1 > sb_count ? sb_count : view + 1;   // stay on the same text while scrolled back
}

static void pick_font(int rows, int cols)
{
    static const TermFont *const fonts[] = {&f6x13, &f6x10, &f5x8, &f4x8, &f4x6};
    font = &f4x6;
    for (auto f : fonts)
        if (f->w * cols <= W && f->h * rows <= H) { font = f; break; }
    xoff = (W - font->w * cols) / 2;
    yoff = (H - font->h * rows) / 2;
    if (xoff < 0) xoff = 0;
    if (yoff < 0) yoff = 0;
}

static void resized(void *, int rows, int cols)
{
    rows = rows < 2 ? 2 : rows > vt::Term::MAXR ? vt::Term::MAXR : rows;
    cols = cols < 10 ? 10 : cols > vt::Term::MAXC ? vt::Term::MAXC : cols;
    // never pick a size no font can show
    if (cols * 4 > W) cols = W / 4;
    if (rows * 6 > H) rows = H / 6;
    term.resize(rows, cols);
    pick_font(rows, cols);
    view = 0;
    full_redraw = true;
}

static void bell(void *)
{
    // a short visual bell: invert the backlight level briefly
    tft.setBrightness(255);
    delay(30);
    tft.setBrightness(prefs.getUChar("bright", 70) * 255 / 100);
}

static void set_brightness(int pct)
{
    pct = pct < 0 ? 0 : pct > 100 ? 100 : pct;
    prefs.putUChar("bright", (uint8_t)pct);
    tft.setBrightness(pct * 255 / 100);
}

// OSC 777;... private controls from the Cardputer (handled before the terminal sees them)
static char osc_buf[64];
static int osc_len = -1;   // -1: not collecting
static int osc_state = 0;  // 0 idle, 1 saw ESC, 2 saw ESC ], collecting "777;"

static bool private_osc(const char *s)
{
    if (strncmp(s, "777;", 4)) return false;
    s += 4;
    if (!strncmp(s, "bright;", 7)) set_brightness(atoi(s + 7));
    else if (!strncmp(s, "scroll;", 7)) {
        int d = atoi(s + 7);
        view += d;
        if (view < 0) view = 0;
        if (view > sb_count) view = sb_count;
        full_redraw = true;
    } else if (!strncmp(s, "rot;", 4)) {
        int r = atoi(s + 4);
        prefs.putUChar("rot", (uint8_t)r);
        tft.setRotation(r ? 1 : 3);
        full_redraw = true;
    } else if (!strncmp(s, "repaint", 7)) full_redraw = true;
    return true;
}

static void draw_rows()
{
    int rows = term.rows, cols = term.cols;
    bool show_cursor = term.cursor_on && view == 0 && cursor_phase;
    int fh = font->h;
    int pw = cols * font->w;
    if (full_redraw) {
        tft.fillScreen(pal.def_bg == 0 ? TFT_BLACK : tft.color565(0, 0, 0));
    }
    for (int r = 0; r < rows; r++) {
        int src = r - view;   // negative: from the scrollback
        bool dirty = full_redraw || term.row_dirty(r) || r == last_cur_row || (r == term.y && view == 0) || view;
        if (!dirty) continue;
        uint16_t *buf = linebuf[lb];
        lb ^= 1;
        tft.waitDMA();
        if (src >= 0) {
            vt::draw_row(term, src, *font, pal, buf, pw, 0, cols, (show_cursor && src == term.y) ? term.x : -1, true);
        } else {
            int idx = sb_count + src;   // 0 = oldest kept
            if (idx < 0) {
                for (int i = 0; i < pw * fh; i++) buf[i] = pal.def_bg;
            } else {
                int slot = (sb_head - sb_count + idx + sb_cap) % sb_cap;
                // draw a scrollback row through a temporary terminal row view
                vt::Cell *saved = term.row(0);
                vt::Cell tmp[vt::Term::MAXC];
                memcpy(tmp, saved, sizeof tmp);
                memcpy(saved, sb + (size_t)slot * vt::Term::MAXC, sizeof tmp);
                vt::draw_row(term, 0, *font, pal, buf, pw, 0, cols, -1, true);
                memcpy(saved, tmp, sizeof tmp);
            }
        }
        tft.pushImageDMA(xoff, yoff + r * fh, pw, fh, (lgfx::swap565_t *)buf);
    }
    if (view) {
        // a scroll position marker on the right edge
        tft.waitDMA();
        int total = sb_count + rows;
        int h = H * rows / total, y = H * (sb_count - view) / total;
        tft.fillRect(W - 2, 0, 2, H, TFT_BLACK);
        tft.fillRect(W - 2, y, 2, h < 4 ? 4 : h, TFT_DARKGREY);
    } else if (full_redraw && xoff + pw < W) {
        tft.waitDMA();
        tft.fillRect(xoff + pw, 0, W - xoff - pw, H, TFT_BLACK);
    }
    last_cur_row = view ? -1 : term.y;
    term.clear_dirty();
    full_redraw = false;
}

// ---------------------------------------------------------------- touch (XPT2046, bit-banged)
static constexpr int T_CLK = 25, T_MOSI = 32, T_MISO = 39, T_CS = 33, T_IRQ = 36;
static int touch_read(uint8_t cmd)
{
    digitalWrite(T_CS, LOW);
    for (int i = 7; i >= 0; i--) {
        digitalWrite(T_MOSI, (cmd >> i) & 1);
        digitalWrite(T_CLK, HIGH);
        delayMicroseconds(1);
        digitalWrite(T_CLK, LOW);
        delayMicroseconds(1);
    }
    int v = 0;
    for (int i = 0; i < 16; i++) {
        digitalWrite(T_CLK, HIGH);
        delayMicroseconds(1);
        v = v << 1 | digitalRead(T_MISO);
        digitalWrite(T_CLK, LOW);
        delayMicroseconds(1);
    }
    digitalWrite(T_CS, HIGH);
    return (v >> 4) & 0xfff;
}
static bool touch_y(int *y)
{
    if (digitalRead(T_IRQ) == HIGH) return false;
    int z = touch_read(0xB1);
    if (z < 200) return false;
    // in the panel's landscape orientation the raw X axis runs along the screen's height
    int a = touch_read(0xD1), b = touch_read(0xD1);
    *y = (a + b) / 2;
    return true;
}

void setup()
{
    setCpuFrequencyMhz(240);
    Serial.setRxBufferSize(16384);
    Serial.begin(BAUD);
    pinMode(T_CLK, OUTPUT);
    pinMode(T_MOSI, OUTPUT);
    pinMode(T_CS, OUTPUT);
    pinMode(T_MISO, INPUT);
    pinMode(T_IRQ, INPUT);
    digitalWrite(T_CS, HIGH);
    prefs.begin("dark116", false);
    tft.init();
    tft.setRotation(prefs.getUChar("rot", 0) ? 1 : 3);
    tft.setBrightness(prefs.getUChar("bright", 70) * 255 / 100);
    tft.fillScreen(TFT_BLACK);
    tft.startWrite();
    pal.swap_bytes = true;
    pal.init(0xd8d8d8, 0x000000);
    for (auto &b : linebuf) b = (uint16_t *)heap_caps_malloc(W * 13 * 2, MALLOC_CAP_DMA);
    term.init(30, 80);
    term.reply = reply;
    term.scroll_out = scroll_out;
    term.resized = resized;
    term.bell = bell;
    pick_font(30, 80);
    for (int cap : {300, 200, 120, 60}) {
        sb = (vt::Cell *)malloc((size_t)cap * vt::Term::MAXC * sizeof(vt::Cell));
        if (sb) { sb_cap = cap; break; }
    }
    // a waiting message until the Cardputer talks
    const char *hello = "\033[2J\033[H\033[1;32mdark116 OS\033[0m terminal\r\n\r\nWaiting for the Cardputer on P1 (2 Mbaud)...\r\n";
    term.feed(hello, strlen(hello));
    draw_rows();
    // tell the Cardputer we are here (an unsolicited DA reply)
    Serial.write("\033[?62;22c");
}

static int touch_last = -1, touch_acc = 0;
static uint32_t esc_t = 0;

// Spot "ESC ] 777;... (BEL | ESC \\)" without disturbing the rest of the stream.
static void feed_byte(uint8_t c)
{
    if (osc_state == 1) {
        if (c == ']') { osc_state = 2; osc_len = 0; return; }
        osc_state = 0;
        term.feed((uint8_t)27);
    }
    if (osc_state == 3) {   // ESC inside an OSC: ST is ESC backslash
        osc_state = 0;
        osc_buf[osc_len] = 0;
        if (!private_osc(osc_buf)) { term.feed("\033]", 2); term.feed(osc_buf, osc_len); term.feed((uint8_t)7); }
        if (c != '\\') term.feed(c);
        return;
    }
    if (osc_state == 2) {
        if (c == 7) {
            osc_state = 0;
            osc_buf[osc_len] = 0;
            if (!private_osc(osc_buf)) { term.feed("\033]", 2); term.feed(osc_buf, osc_len); term.feed((uint8_t)7); }
            return;
        }
        if (c == 27) { osc_state = 3; return; }
        if (osc_len < (int)sizeof osc_buf - 1) osc_buf[osc_len++] = (char)c;
        return;
    }
    if (c == 27) { osc_state = 1; esc_t = millis(); return; }
    term.feed(c);
}

void loop()
{
    // take everything that has arrived, then draw at most every 16 ms
    uint32_t t0 = millis();
    bool got = false;
    uint8_t buf[512];
    while (Serial.available()) {
        int n = Serial.read(buf, sizeof buf);
        if (n <= 0) break;
        for (int i = 0; i < n; i++) { tdk_home_feed(buf[i]); feed_byte(buf[i]); }
        got = true;
        if (view) { view = 0; full_redraw = true; }
        if (millis() - t0 > 12) break;
    }
    // a lone ESC (nothing followed it) still reaches the terminal
    if (osc_state == 1 && !Serial.available() && millis() - esc_t > 20) { term.feed((uint8_t)27); osc_state = 0; }
    (void)got;
    uint32_t now = millis();
    if (now - cursor_t > 530) {
        cursor_t = now;
        cursor_phase = !cursor_phase;
        term.touch(term.y);
    }
    // touch: drag to scroll back
    int ty;
    if (touch_y(&ty)) {
        if (touch_last >= 0) {
            touch_acc += ty - touch_last;
            int step = 4096 / 40;   // about one text row per 6 px of finger travel
            while (touch_acc > step) { touch_acc -= step; if (view < sb_count) { view++; full_redraw = true; } }
            while (touch_acc < -step) { touch_acc += step; if (view > 0) { view--; full_redraw = true; } }
        }
        touch_last = ty;
    } else {
        touch_last = -1;
        touch_acc = 0;
    }
    draw_rows();
    if (!Serial.available()) delay(4);
}
