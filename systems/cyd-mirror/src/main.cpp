// CYD second screen for the Cardputer ADV, over serial on P1 (LINK_P1: RXD <- G3, TXD -> G4) or CN1
// (IO27 <- G3, IO22 -> G4). Two protocols, told apart by their sync bytes:
//   A5 5A  screen mirror from the Etsy app (its mirror.cpp): the 240x135 picture, scaled up here;
//          the BOOT button cycles sharp / smooth / pixel-exact 1:1.
//          A frame exactly the panel's size (320x240, e.g. SnakeByte's second screen) is drawn
//          1:1 as its rows arrive, with no frame buffer: the ESP32's largest free block is
//          ~110 KB, too small for a 150 KB copy.
//   A5 6B  NucleoOS panel link (its extdisp_link.hpp): the panel commands NucleoOS would send an SPI
//          module, written to this ILI9341 as they come; touch samples go back the same way.
#include "tdk_return_cyd.h"
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Preferences.h>

constexpr uint32_t BAUD = 2000000;  // must match the Cardputer firmware
#ifdef LINK_P1
// P1 RXD/TXD: UART0, shared with the USB-serial chip, so there's no status log.
constexpr int LINK_RX = 3;
constexpr int LINK_TX = 1;
static HardwareSerial& Link = Serial;
#else
// CN1: free GPIOs, leaving USB serial for the status log.
constexpr int LINK_RX = 27;
constexpr int LINK_TX = 22;
static HardwareSerial Link(2);
#endif
constexpr int BOOT_BTN = 0;
// The CYD is powered from the Cardputer's 5V OUT, which sags when the Cardputer's WiFi
// transmits. Capping the backlight and running the CPU at 80 MHz keeps the CYD's draw low.
constexpr uint8_t MAX_BACKLIGHT = 150;
constexpr uint32_t CPU_MHZ = 80;

class LGFX : public lgfx::LGFX_Device {
#ifdef PANEL_ST7789
    lgfx::Panel_ST7789 panel;
#else
    lgfx::Panel_ILI9341 panel;
#endif
    lgfx::Light_PWM light;

public:
    lgfx::Bus_SPI bus;  // the NucleoOS bridge writes to it directly

    LGFX() {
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
#ifdef PANEL_ST7789
        p.invert = true;
#else
        p.invert = false;
#endif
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
static bool bridge = false;  // NucleoOS owns the panel (A5 6B frames)

// ---------- frame state ----------

constexpr int MAX_W = 320, MAX_H = 240;
static uint16_t* fb = nullptr;  // source frame, big-endian RGB565 as received
static int srcW = 0, srcH = 0;
static bool direct = false;     // panel-sized frame: rows go straight to the panel, no fb
static bool dirty[MAX_H];
static bool anyDirty = false;
// BOOT cycles through these. Sharp and smooth scale the picture as large as it fits
// without distorting it (240x135 -> 320x180); sharp copies the nearest pixel so text keeps
// hard edges. The strips left over are painted with the picture's own edge colour.
enum Mode : uint8_t { M_SHARP, M_SMOOTH, M_EXACT, M_COUNT };
static uint8_t mode = M_SHARP;
static bool gotFrame = false;
static uint8_t brightness = 255;
static uint32_t noteUntil = 0;

static void requestFull() {
    static uint32_t last = 0;
    if (millis() - last < 250) return;
    last = millis();
    Link.write('R');
}

static void markAll() {
    for (int y = 0; y < srcH; y++) dirty[y] = true;
    anyDirty = true;
}

// ---------- drawing ----------

// Where the scaled picture sits on the panel.
static int OW = 320, OH = 240, OX = 0, OY = 0;

// Source pixel (or left/top pixel + weight 0..32 for smooth) for each picture column/row.
static uint16_t xIdx[320], yIdx[240];
static uint8_t xW[320], yW[240];
static int mapW = 0, mapH = 0, mapMode = -1;

static void mapAxis(int n, int src, uint16_t* idx, uint8_t* w) {
    for (int i = 0; i < n; i++) {
        if (mode == M_SHARP) {
            idx[i] = (2 * i + 1) * src / (2 * n);  // pixel centres
            w[i] = 0;
        } else {
            int f = max(0, ((2 * i + 1) * src * 16) / (2 * n) - 8);  // 1/16 px, centre-aligned
            idx[i] = min(f >> 4, src - 1);
            w[i] = idx[i] < src - 1 ? (f & 15) * 2 : 0;
        }
    }
}

static void buildMaps() {
    if (mapW == srcW && mapH == srcH && mapMode == mode) return;
    mapW = srcW;
    mapH = srcH;
    mapMode = mode;
    if (srcW * 240 >= srcH * 320) {
        OW = 320;
        OH = srcH * 320 / srcW;
    } else {
        OH = 240;
        OW = srcW * 240 / srcH;
    }
    OX = (320 - OW) / 2;
    OY = (240 - OH) / 2;
    mapAxis(OW, srcW, xIdx, xW);
    mapAxis(OH, srcH, yIdx, yW);
}

static inline uint16_t be(uint16_t v) { return (v >> 8) | (v << 8); }

// a + (b - a) * w / 32, native RGB565
static inline uint16_t lerp565(uint16_t a, uint16_t b, uint8_t w) {
    if (!w) return a;
    uint32_t A = (a | (uint32_t)a << 16) & 0x07E0F81F;
    uint32_t B = (b | (uint32_t)b << 16) & 0x07E0F81F;
    uint32_t C = ((A * (32 - w) + B * w) >> 5) & 0x07E0F81F;
    return C | C >> 16;
}

// Source row `y` scaled to the picture width (smooth mode), with a small cache since
// neighbouring panel rows reuse the same source rows.
static int hRowWhich[2] = {-1, -1};
static const uint16_t* hRow(int y) {
    static uint16_t rows[2][320];
    static int next = 0;
    int* which = hRowWhich;
    for (int i = 0; i < 2; i++)
        if (which[i] == y) return rows[i];
    int i = next;
    next ^= 1;
    which[i] = y;
    const uint16_t* s = fb + y * srcW;
    for (int x = 0; x < OW; x++) {
        int sx = xIdx[x];
        rows[i][x] = lerp565(be(s[sx]), be(s[min(sx + 1, srcW - 1)]), xW[x]);
    }
    return rows[i];
}

static void drawNote();

// The colour most of row `y` has (native RGB565), so the strips above and below the
// picture continue its header and footer instead of being black bars.
static uint16_t edgeColor(int y) {
    const uint16_t* r = fb + y * srcW;
    uint16_t c[5] = {r[0], r[srcW / 4], r[srcW / 2], r[srcW * 3 / 4], r[srcW - 1]};
    int best = 0, bestN = 0;
    for (int i = 0; i < 5; i++) {
        int n = 0;
        for (int j = 0; j < 5; j++) n += c[j] == c[i];
        if (n > bestN) { bestN = n; best = i; }
    }
    return be(c[best]);
}

static void present() {
    if (!anyDirty || !fb) return;
    anyDirty = false;
    tft.startWrite();
    if (mode == M_EXACT) {
        int ox = (320 - srcW) / 2, oy = (240 - srcH) / 2;
        for (int y = 0; y < srcH; y++) {
            if (!dirty[y]) continue;
            tft.pushImage(ox, oy + y, srcW, 1, (const lgfx::swap565_t*)(fb + y * srcW));
        }
    } else {
        buildMaps();
        hRowWhich[0] = hRowWhich[1] = -1;  // source rows may have changed since last time
        if (OY && dirty[0]) tft.fillRect(0, 0, 320, OY, edgeColor(0));
        if (OY && dirty[srcH - 1]) tft.fillRect(0, OY + OH, 320, 240 - OY - OH, edgeColor(srcH - 1));
        static uint16_t out[320];
        for (int oy = 0; oy < OH; oy++) {
            int y0 = yIdx[oy], y1 = min(y0 + 1, srcH - 1);
            if (!dirty[y0] && !(yW[oy] && dirty[y1])) continue;
            if (mode == M_SHARP) {
                const uint16_t* s = fb + y0 * srcW;
                for (int x = 0; x < OW; x++) out[x] = s[xIdx[x]];
                tft.pushImage(OX, OY + oy, OW, 1, (const lgfx::swap565_t*)out);
            } else {
                const uint16_t* a = hRow(y0);
                if (!yW[oy]) {
                    tft.pushImage(OX, OY + oy, OW, 1, (const lgfx::rgb565_t*)a);
                    continue;
                }
                const uint16_t* b = hRow(y1);
                for (int x = 0; x < OW; x++) out[x] = lerp565(a[x], b[x], yW[oy]);
                tft.pushImage(OX, OY + oy, OW, 1, (const lgfx::rgb565_t*)out);
            }
        }
    }
    for (int y = 0; y < srcH; y++) dirty[y] = false;
    if (noteUntil) drawNote();
    tft.endWrite();
}

static void setBacklight(uint8_t b) { tft.setBrightness((uint16_t)b * MAX_BACKLIGHT / 255); }

static uint32_t brownouts = 0;
static bool brownedOut = false;

// Shown along the bottom for a few seconds after a brownout reset.
static void drawNote() {
    if (!brownedOut) return;
    tft.setTextDatum(bottom_center);
    tft.setFont(&fonts::Font2);
    tft.setTextColor(tft.color565(240, 70, 60), TFT_BLACK);
    tft.drawString("Restarted after a power dip (" + String(brownouts) + ")", 160, 239);
}

static void waitingScreen() {
    tft.fillScreen(TFT_BLACK);
    tft.setTextDatum(middle_center);
    tft.setFont(&fonts::FreeSansBold12pt7b);
    tft.setTextColor(tft.color565(241, 100, 30));
    tft.drawString("Cardputer Mirror", 160, 100);
    tft.setFont(&fonts::Font2);
    tft.setTextColor(tft.color565(150, 150, 160));
    tft.drawString("Waiting for the Cardputer...", 160, 135);
    if (brownouts) {
        tft.setTextColor(brownedOut ? tft.color565(240, 70, 60) : tft.color565(90, 90, 100));
        String msg = brownedOut ? "Restarted after a power dip" : "Power dips so far";
        tft.drawString(msg + " (" + String(brownouts) + ")", 160, 170);
    }
}

// ---------- packets ----------

enum : uint8_t { P_BEGIN = 1, P_ROW = 2, P_END = 3, P_BRIGHT = 4 };
constexpr int MAX_PAYLOAD = 2 + 2 * MAX_W + MAX_W / 128 + 2;

static bool frameBad = false;
static uint32_t rxBytes = 0, goodPackets = 0, badPackets = 0, framesDrawn = 0;

static void onBegin(const uint8_t* p, int len) {
    if (len < 5) { frameBad = true; return; }
    int w = p[0] | p[1] << 8, h = p[2] | p[3] << 8;
    bool full = p[4];
    frameBad = false;
    if (w < 1 || h < 1 || w > MAX_W || h > MAX_H) { frameBad = true; return; }
    if (w == MAX_W && h == MAX_H) {
        if (!direct) {
            free(fb);
            fb = nullptr;
            direct = true;
            srcW = w;
            srcH = h;
            tft.fillScreen(TFT_BLACK);
            if (!full) frameBad = true;  // the rest of the picture is gone: ask for all of it
        }
        if (!gotFrame) {
            gotFrame = true;
            noteUntil = 0;
        }
        return;
    }
    direct = false;
    if (w != srcW || h != srcH || !fb) {
        free(fb);
        fb = (uint16_t*)calloc((size_t)w * h, 2);
        srcW = w;
        srcH = h;
        tft.fillScreen(TFT_BLACK);
        if (!fb) { srcW = srcH = 0; return; }
        if (!full) frameBad = true;  // we have nothing to apply a partial frame to
    }
    if (!gotFrame) {
        gotFrame = true;
        tft.fillScreen(TFT_BLACK);
        if (brownedOut) noteUntil = millis() + 8000;
    }
}

static void onRow(const uint8_t* p, int len) {
    static uint16_t line[MAX_W];
    if ((!fb && !direct) || len < 2) { frameBad = true; return; }
    int y = p[0] | p[1] << 8;
    if (y >= srcH) { frameBad = true; return; }
    uint8_t* d = direct ? (uint8_t*)line : (uint8_t*)(fb + y * srcW);
    int x = 0, i = 2;
    while (i < len) {
        uint8_t t = p[i++];
        int n = (t & 0x7F) + 1;
        if (x + n > srcW) { frameBad = true; return; }
        if (t & 0x80) {
            if (i + 2 > len) { frameBad = true; return; }
            for (int k = 0; k < n; k++, x++) {
                d[x * 2] = p[i];
                d[x * 2 + 1] = p[i + 1];
            }
            i += 2;
        } else {
            if (i + n * 2 > len) { frameBad = true; return; }
            memcpy(d + x * 2, p + i, n * 2);
            x += n;
            i += n * 2;
        }
    }
    if (x != srcW) { frameBad = true; return; }
    if (direct) {
        tft.pushImage(0, y, srcW, 1, (const lgfx::swap565_t*)line);
        return;
    }
    dirty[y] = true;
    anyDirty = true;
}

static void onPacket(uint8_t type, const uint8_t* p, int len) {
    switch (type) {
        case P_BEGIN: onBegin(p, len); break;
        case P_ROW: onRow(p, len); break;
        case P_END:
            present();
            framesDrawn++;
            if (frameBad) requestFull();
            else Link.write('K');
            break;
        case P_BRIGHT:
            if (len >= 1) setBacklight(brightness = p[0]);
            break;
    }
}

static uint16_t crc16(const uint8_t* p, size_t n, uint16_t c = 0xFFFF) {
    while (n--) {
        c ^= (uint16_t)*p++ << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (c << 1) ^ 0x1021 : c << 1;
    }
    return c;
}

static void onLink(uint8_t type, const uint8_t* p, int len);
static void linkError();
static void leaveBridge();
static void onGame(uint8_t type, const uint8_t* p, int len);
static bool game = false;

// Byte-at-a-time parser: A5 5A|6B | type | len LE16 | payload | crc LE16
static void feed(uint8_t c) {
    static uint8_t buf[3 + MAX_PAYLOAD + 2];
    static int state = 0, pos = 0, need = 0;
    static bool link = false, gstream = false;
    switch (state) {
        case 0: if (c == 0xA5) state = 1; break;
        case 1:
            link = c == 0x6B;
            gstream = c == 0x7C;
            state = (c == 0x5A || link || gstream) ? 2 : (c == 0xA5 ? 1 : 0);
            pos = 0;
            break;
        case 2:  // header: type, len lo, len hi
            buf[pos++] = c;
            if (pos == 3) {
                need = buf[1] | buf[2] << 8;
                if (need > MAX_PAYLOAD) {
                    if (link || gstream) linkError();
                    else { frameBad = true; requestFull(); }
                    state = 0;
                } else {
                    state = 3;
                }
            }
            break;
        case 3:
            buf[pos++] = c;
            if (pos == 3 + need + 2) {
                uint16_t got = buf[3 + need] | buf[4 + need] << 8;
                if (got == crc16(buf, 3 + need)) {
                    goodPackets++;
                    if (gstream) onGame(buf[0], buf + 3, need);
                    else if (link) onLink(buf[0], buf + 3, need);
                    else {
                        if (bridge) leaveBridge();
                        onPacket(buf[0], buf + 3, need);
                    }
                } else {
                    badPackets++;
                    if (link || gstream) linkError();
                    else { frameBad = true; requestFull(); }
                }
                state = 0;
            }
            break;
    }
}

// ---------- NucleoOS panel link ----------

enum : uint8_t { L_HELLO = 0x10, L_SEQ = 0x11, L_RLE16 = 0x13, L_REPEAT = 0x14, L_BL = 0x15 };
enum : uint8_t { C_HELLO = 0x90, C_TOUCH = 0x91, C_ERR = 0x92 };

static void sendLink(uint8_t type, const uint8_t* p, size_t n) {
    uint8_t h[5] = {0xA5, 0x6B, type, (uint8_t)(n & 0xFF), (uint8_t)(n >> 8)};
    uint16_t c = crc16(p, n, crc16(h + 2, 3));
    uint8_t t[2] = {(uint8_t)(c & 0xFF), (uint8_t)(c >> 8)};
    Link.write(h, 5);
    if (n) Link.write(p, n);
    Link.write(t, 2);
}

static void linkError() {
    static uint32_t last = 0;
    if ((!bridge && !game) || millis() - last < 250) return;
    last = millis();
    sendLink(C_ERR, nullptr, 0);
}

// The panel settings NucleoOS sent, kept so a CYD that reboots mid-session draws the right way round.
static uint8_t lastCmd = 0;
static int cmdData = 0;  // data bytes since lastCmd

static void rememberCmd(uint8_t c) {
    lastCmd = c;
    cmdData = 0;
    if ((c == 0x20 || c == 0x21) && prefs.getUChar("inv", 0xFF) != c) prefs.putUChar("inv", c);
}

static void rememberData(uint8_t d) {  // the first data byte after a command
    const char* key = lastCmd == 0x36 ? "madctl" : lastCmd == 0x3A ? "colmod" : nullptr;
    if (key && prefs.getUChar(key, 0xFF) != d) prefs.putUChar(key, d);
}

static void enterBridge() {
    if (bridge) return;
    game = false;
    bridge = true;
    gotFrame = true;  // stop asking the Etsy app for frames
    noteUntil = 0;
    tft.startWrite();  // CS low for as long as NucleoOS owns the panel
    static const struct { const char* key; uint8_t cmd; } saved[] = {{"madctl", 0x36}, {"colmod", 0x3A}};
    for (auto& r : saved) {
        uint8_t v = prefs.getUChar(r.key, 0xFF);
        if (v == 0xFF) continue;
        tft.bus.writeCommand(r.cmd, 8);
        tft.bus.writeData(v, 8);
    }
    uint8_t inv = prefs.getUChar("inv", 0xFF);
    if (inv != 0xFF) tft.bus.writeCommand(inv, 8);
    tft.bus.wait();
}

static void leaveBridge() {
    bridge = false;
    game = false;
    tft.endWrite();
    tft.init();  // back to our own panel settings for the mirror
    tft.setRotation(1);
    setBacklight(brightness);
    tft.fillScreen(TFT_BLACK);
    markAll();
    direct = false;  // the next frame starts over (and is asked for in full)
    requestFull();
}

static void onLink(uint8_t type, const uint8_t* p, int len) {
    if (type == L_HELLO) {
        enterBridge();
        // 4th byte: 2 = also speaks the GBDuo game stream (A5 7C). Older readers take the first three.
#ifdef PANEL_ST7789
        const uint8_t hello[4] = {1, 1, 2, 2};
#else
        const uint8_t hello[4] = {1, 1, 1, 2};
#endif
        sendLink(C_HELLO, hello, 4);
        return;
    }
    enterBridge();
    auto& bus = tft.bus;
    switch (type) {
        case L_SEQ:
            for (int i = 0; i < len;) {
                uint8_t h = p[i++];
                int n = (h & 0x7F) + 1;
                if (i + n > len) { linkError(); return; }
                if (h & 0x80) {
                    if (cmdData == 0) rememberData(p[i]);
                    cmdData += n;
                    bus.writeBytes(p + i, n, true, false);
                } else {
                    for (int k = 0; k < n; k++) {
                        rememberCmd(p[i + k]);
                        bus.writeCommand(p[i + k], 8);
                    }
                }
                i += n;
            }
            break;
        case L_RLE16:
            for (int i = 0; i < len;) {
                uint8_t t = p[i++];
                int n = (t & 0x7F) + 1;
                if (t & 0x80) {
                    if (i + 2 > len) { linkError(); return; }
                    bus.writeDataRepeat(p[i] | p[i + 1] << 8, 16, n);
                    i += 2;
                } else {
                    if (i + n * 2 > len) { linkError(); return; }
                    bus.writeBytes(p + i, n * 2, true, false);
                    i += n * 2;
                }
            }
            break;
        case L_REPEAT:
            if (len >= 9) {
                uint32_t v = p[1] | p[2] << 8 | p[3] << 16 | (uint32_t)p[4] << 24;
                uint32_t n = p[5] | p[6] << 8 | p[7] << 16 | (uint32_t)p[8] << 24;
                bus.writeDataRepeat(v, p[0], n);
            }
            break;
        case L_BL:
            if (len >= 1) setBacklight(brightness = p[0]);
            break;
    }
}

// ---------- GBDuo game stream (A5 7C) ----------
// The Game Boy picture, 160x144, as palette indices: the Cardputer sends only the parts of rows that
// changed, run-length coded, and this side scales it to the panel. 2 Mbaud is ~200 KB/s, so 16-bit
// pixels (46 KB a frame) would give a few frames a second; indices with RLE give many more.
//   BEGIN  mode (0 fit smooth, 1 fit sharp, 2 1.5x, 3 stretch), turned (0/1), flags (bit 0: clear all)
//   PAL    first, count, count x RGB565 (LE)
//   ROW    y, x0, n, tokens: 10cccccc run (+1 index), 00cccccc literal bytes, 01cccccc literal nibbles
//   END    draw what changed
enum : uint8_t { G_BEGIN = 1, G_PAL = 2, G_ROW = 3, G_END = 4 };
constexpr int GW = 160, GH = 144;
static uint8_t* gidx = nullptr;
static uint16_t gpal[256];
static bool gdirty[GH];
static int gMode = -1, gTurned = -1;
static int GOW = 266, GOH = 240, GOX = 27, GOY = 0;
static uint16_t gxI[320], gyI[240];
static uint8_t gxW[320], gyW[240];
static bool gSmooth = true;

static void gmap(int n, int src, uint16_t* idx, uint8_t* w, bool smooth) {
    for (int i = 0; i < n; i++) {
        if (!smooth) {
            idx[i] = (2 * i + 1) * src / (2 * n);
            w[i] = 0;
        } else {
            int f = max(0, ((2 * i + 1) * src * 16) / (2 * n) - 8);
            idx[i] = min(f >> 4, src - 1);
            w[i] = idx[i] < src - 1 ? (f & 15) * 2 : 0;
        }
    }
}

static void enterGame(int turned) {
    if (bridge) {
        bridge = false;
        tft.endWrite();
    }
    free(fb);   // the mirror's frame buffer: its RAM goes to the game picture
    fb = nullptr;
    srcW = srcH = 0;
    direct = false;
    if (!gidx) gidx = (uint8_t*)calloc(GW * GH, 1);
    game = true;
    gotFrame = true;
    noteUntil = 0;
    tft.init();
    // Rotation 3 is this CYD's right way up for full frames (SnakeByte found the same: rotation 1 is
    // turned 180 here).
    tft.setRotation(turned ? 1 : 3);
    setBacklight(brightness);
    tft.fillScreen(TFT_BLACK);
    gTurned = turned;
}

static void gamePresent() {
    if (!gidx) return;
    static uint16_t out[320], hr[2][320];
    static int hy[2];
    hy[0] = hy[1] = -1;
    int last = 0;
    auto hrow = [&](int y) -> const uint16_t* {   // a source row scaled across, native RGB565
        for (int i = 0; i < 2; i++)
            if (hy[i] == y) { last = i; return hr[i]; }
        int i = last ^ 1;
        last = i;
        hy[i] = y;
        const uint8_t* s = gidx + y * GW;
        for (int x = 0; x < GOW; x++) {
            int k = gxI[x];
            hr[i][x] = lerp565(gpal[s[k]], gpal[s[min(k + 1, GW - 1)]], gxW[x]);
        }
        return hr[i];
    };
    tft.startWrite();
    for (int oy = 0; oy < GOH; oy++) {
        int y0 = gyI[oy], y1 = min(y0 + 1, GH - 1);
        if (!gdirty[y0] && !(gyW[oy] && gdirty[y1])) continue;
        if (!gSmooth) {
            const uint8_t* s = gidx + y0 * GW;
            for (int x = 0; x < GOW; x++) out[x] = gpal[s[gxI[x]]];
            tft.pushImage(GOX, GOY + oy, GOW, 1, (const lgfx::rgb565_t*)out);
            continue;
        }
        const uint16_t* a = hrow(y0);
        if (!gyW[oy]) {
            tft.pushImage(GOX, GOY + oy, GOW, 1, (const lgfx::rgb565_t*)a);
            continue;
        }
        const uint16_t* b = hrow(y1);
        for (int x = 0; x < GOW; x++) out[x] = lerp565(a[x], b[x], gyW[oy]);
        tft.pushImage(GOX, GOY + oy, GOW, 1, (const lgfx::rgb565_t*)out);
    }
    tft.endWrite();
    for (int y = 0; y < GH; y++) gdirty[y] = false;
}

static void onGame(uint8_t type, const uint8_t* p, int len) {
    switch (type) {
        case G_BEGIN: {
            if (len < 3) return;
            int mode = p[0] & 3, turned = p[1] & 1;
            if (!game || turned != gTurned) enterGame(turned);
            if (!gidx) return;
            if (mode != gMode) {
                gMode = mode;
                if (mode == 2) { GOW = 240; GOH = 216; }
                else if (mode == 3) { GOW = 320; GOH = 240; }
                else { GOW = 266; GOH = 240; }
                GOX = (320 - GOW) / 2;
                GOY = (240 - GOH) / 2;
                gSmooth = mode != 1;
                gmap(GOW, GW, gxI, gxW, gSmooth);
                gmap(GOH, GH, gyI, gyW, gSmooth);
                tft.fillScreen(TFT_BLACK);
                for (int y = 0; y < GH; y++) gdirty[y] = true;
            }
            if (p[2] & 1) {
                memset(gidx, 0, GW * GH);
                for (int y = 0; y < GH; y++) gdirty[y] = true;
            }
            break;
        }
        case G_PAL: {
            if (len < 2) return;
            int first = p[0], n = p[1];
            if (len < 2 + n * 2) { linkError(); return; }
            for (int i = 0; i < n && first + i < 256; i++) gpal[first + i] = p[2 + i * 2] | p[3 + i * 2] << 8;
            break;
        }
        case G_ROW: {
            if (!game || !gidx || len < 3) return;
            int y = p[0], x = p[1], n = p[2];
            if (y >= GH || x + n > GW) { linkError(); return; }
            uint8_t* d = gidx + y * GW;
            int end = x + n, i = 3;
            while (i < len && x < end) {
                uint8_t t = p[i++];
                int c = (t & 63) + 1, k = t >> 6;
                if (x + c > end) { linkError(); return; }
                if (k == 2) {
                    if (i >= len) { linkError(); return; }
                    memset(d + x, p[i++], c);
                } else if (k == 0) {
                    if (i + c > len) { linkError(); return; }
                    memcpy(d + x, p + i, c);
                    i += c;
                } else {
                    int nb = (c + 1) / 2;
                    if (i + nb > len) { linkError(); return; }
                    for (int j = 0; j < c; j++) d[x + j] = (j & 1) ? (p[i + j / 2] & 15) : (p[i + j / 2] >> 4);
                    i += nb;
                }
                x += c;
            }
            gdirty[y] = true;
            break;
        }
        case G_END:
            if (game) gamePresent();
            break;
    }
}

// XPT2046 on its own pins, bit-banged; sampled the way NucleoOS samples its SPI module so its
// calibration and gestures see the same raw numbers.
constexpr int T_CLK = 25, T_MOSI = 32, T_MISO = 39, T_CS = 33, T_IRQ = 36;
constexpr int XPT_X = 0xD0, XPT_Y = 0x90, XPT_Z1 = 0xB0, XPT_Z2 = 0xC0, XPT_IDLE = 0x80, XPT_Z_TOUCH = 300;

static int xpt(uint8_t cmd) {
    digitalWrite(T_CS, LOW);
    for (int i = 7; i >= 0; i--) {
        digitalWrite(T_MOSI, (cmd >> i) & 1);
        digitalWrite(T_CLK, HIGH);
        delayMicroseconds(1);
        digitalWrite(T_CLK, LOW);
        delayMicroseconds(1);
    }
    uint32_t v = 0;
    for (int i = 0; i < 16; i++) {
        digitalWrite(T_CLK, HIGH);
        delayMicroseconds(1);
        v = v << 1 | digitalRead(T_MISO);
        digitalWrite(T_CLK, LOW);
        delayMicroseconds(1);
    }
    digitalWrite(T_CS, HIGH);
    if (v & 0x8000) return -1;  // the null bit is always 0
    return (v >> 3) & 0xFFF;
}

static int pressure() {
    int z1 = xpt(XPT_Z1), z2 = xpt(XPT_Z2);
    if (z1 <= 0 || z2 < 0) return 0;
    int z = z1 + 4095 - z2;
    return z < 0 ? 0 : z;
}

static int med3(int a, int b, int c) { return a > b ? (b > c ? b : (a > c ? c : a)) : (a > c ? a : (b > c ? c : b)); }

static void touchBegin() {
    pinMode(T_CLK, OUTPUT);
    pinMode(T_MOSI, OUTPUT);
    pinMode(T_CS, OUTPUT);
    pinMode(T_MISO, INPUT);
    pinMode(T_IRQ, INPUT);
    digitalWrite(T_CS, HIGH);
    digitalWrite(T_CLK, LOW);
    xpt(XPT_IDLE);
}

// One press reads as a burst of on/off samples on this panel (pressure drops out for a sample
// now and then), so a press only ends after RELEASE_MS without contact; until then the last
// position is reported as still down.
constexpr uint32_t RELEASE_MS = 60;

static void touchPoll() {
    static uint32_t last = 0, lastDownMs = 0;
    static bool pressed = false;
    static int px = 0, py = 0, pz = 0, ups = 0;
    if (millis() - last < 20) return;
    last = millis();
    int z = pressure();
    if (z > XPT_Z_TOUCH) {
        int v[3], w[3];
        xpt(XPT_X);
        for (int i = 0; i < 3; i++) v[i] = xpt(XPT_X);
        xpt(XPT_Y);
        for (int i = 0; i < 3; i++) w[i] = xpt(XPT_Y);
        int x = med3(v[0], v[1], v[2]), y = med3(w[0], w[1], w[2]);
        if (x > 0 && y > 0 && x < 4095 && y < 4095) {
            px = x;
            py = y;
            pz = z;
            lastDownMs = millis();
            pressed = true;
        }
    }
    xpt(XPT_IDLE);
    if (pressed && millis() - lastDownMs > RELEASE_MS) {
        pressed = false;
        ups = 3;  // a lift is sent three times: losing it would hold the finger down
    }
    if (!pressed && !ups) return;
    if (!pressed) ups--;
    uint8_t pkt[7] = {(uint8_t)pressed, (uint8_t)px, (uint8_t)(px >> 8), (uint8_t)py, (uint8_t)(py >> 8),
                      (uint8_t)pz, (uint8_t)(pz >> 8)};
    sendLink(C_TOUCH, pkt, sizeof pkt);
}

// ---------- main ----------

void setup() {
    setCpuFrequencyMhz(CPU_MHZ);
#ifndef LINK_P1
    Serial.begin(115200);  // USB: status log
#endif
    Link.setRxBufferSize(32768);
    Link.begin(BAUD, SERIAL_8N1, LINK_RX, LINK_TX);
    pinMode(BOOT_BTN, INPUT_PULLUP);
    prefs.begin("mirror", false);
    mode = prefs.getUChar("mode", M_SHARP);
    if (mode >= M_COUNT) mode = M_SHARP;
    brownouts = prefs.getUInt("brownouts", 0);
    if (esp_reset_reason() == ESP_RST_BROWNOUT) {
        brownedOut = true;
        prefs.putUInt("brownouts", ++brownouts);
    }

    tft.init();
    tft.setRotation(1);
    setBacklight(255);
    waitingScreen();
    touchBegin();
}

void loop() {
    static uint8_t chunk[512];
    int n;
    while ((n = Link.available()) > 0) {
        n = Link.read(chunk, min(n, (int)sizeof(chunk)));
        rxBytes += n;
        for (int i = 0; i < n; i++) { tdk_home_feed(chunk[i]); feed(chunk[i]); }
    }

    if (bridge || game) {
        touchPoll();
        return;
    }

    // Keep asking until the Cardputer answers (it may boot after us, or be busy).
    static uint32_t lastAsk = 0;
    if (!gotFrame && millis() - lastAsk > 1000) {
        lastAsk = millis();
        Link.write('R');
    }

#ifndef LINK_P1
    static uint32_t lastLog = 0;
    if (millis() - lastLog > 2000) {
        lastLog = millis();
        Serial.printf("rx %lu bytes, %lu good / %lu bad packets, %lu frames\n", (unsigned long)rxBytes,
                      (unsigned long)goodPackets, (unsigned long)badPackets, (unsigned long)framesDrawn);
    }
#endif

    if (noteUntil && (int32_t)(millis() - noteUntil) > 0) {
        noteUntil = 0;
        tft.fillRect(0, 222, 320, 18, TFT_BLACK);
        markAll();
        present();
        if (direct) requestFull();
    }

    static bool lastBtn = true;
    static uint32_t btnAt = 0;
    bool btn = digitalRead(BOOT_BTN);
    if (btn != lastBtn && millis() - btnAt > 40) {
        btnAt = millis();
        lastBtn = btn;
        if (!btn && fb) {
            mode = (mode + 1) % M_COUNT;
            prefs.putUChar("mode", mode);
            tft.fillScreen(TFT_BLACK);
            markAll();
            present();
        }
    }
}
