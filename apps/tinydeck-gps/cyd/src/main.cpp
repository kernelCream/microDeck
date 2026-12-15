// TinyDeck GPS, the top screen: a sky plot of the satellites the module reports (where they are, how
// strong, white when the fix uses them) and the fix beside it, from what the Cardputer sends twice a
// second; tap for the compass, tap again for the rest (local time, the sun, the trip). The frame is drawn whole into a sprite in PSRAM and sent when something changed, so it never
// shows half drawn.
#include "tdk_return_cyd.h"
#include <Arduino.h>
#include <Preferences.h>   // (for the board file: PlatformIO finds libraries from here)
#include "cyd_s3_board.h"
#include "compass.h"
#include "fun.h"
#include "gps_link.h"
#include <math.h>

class LGFX : public cyds3::Device {
public:
    LGFX() : cyds3::Device(80000000) {}
};
static LGFX tft;
static LGFX_Sprite spr(&tft);
static cyds3::Link s3link;
namespace F = lgfx::fonts;

namespace col {
static const uint16_t BG = 0x10A3, LINE = 0x31A6, TEXT = 0xEF5D, DIM = 0x9CD3, FAINT = 0x6B4D;
}

// ---------------------------------------------------------------- what the Cardputer says
static GlFix G;
static GlStats T;
static bool have_stats;
static GlCompass K;
static bool have_cmp;
enum { P_SKY, P_COMPASS, P_MORE, P_COUNT };
static int page;
static GlSat SAT[GL_MAX_SATS];
static int NSAT;
static bool have, dirty = true;
static uint32_t heard_at;

static void send(uint8_t type)
{
    uint8_t b[8];
    Serial.write(b, gl_frame(b, type, nullptr, 0));
}
static void poll_link()
{
    static gl_parser_t ps;
    while (Serial.available()) {
        uint8_t c = (uint8_t)Serial.read(), type;
        tdk_home_feed(c);
        const uint8_t *p;
        int len;
        if (!gl_feed(&ps, c, &type, &p, &len)) continue;
        s3link.heard();
        heard_at = millis();
        if (type == GL_FIX && len >= (int)sizeof(GlFix)) { memcpy(&G, p, sizeof G); have = true; dirty = true; }
        else if (type == GL_STATS && len >= (int)sizeof(GlStats)) { memcpy(&T, p, sizeof T); have_stats = true; dirty = true; }
        else if (type == GL_COMPASS && len >= (int)sizeof(GlCompass)) {
            GlCompass k;
            memcpy(&k, p, sizeof k);
            // a turn of under a fifth of a degree isn't worth a frame
            if (page == P_COMPASS && (!have_cmp || k.have != K.have || fabsf(cmp_wrap(k.heading - K.heading)) > 0.2f || k.err != K.err || k.age_s != K.age_s)) dirty = true;
            K = k;
            have_cmp = true;
        }
        else if (type == GL_SATS && len >= 1) {
            int n = p[0] < GL_MAX_SATS ? p[0] : GL_MAX_SATS;
            if (len < 1 + n * 5) continue;
            memcpy(SAT, p + 1, n * 5);
            NSAT = n;
            dirty = true;
        }
    }
}

// ---------------------------------------------------------------- drawing
static void text(int x, int y, const char *t, const lgfx::IFont *f, uint16_t c, lgfx::textdatum_t d = lgfx::top_left)
{
    spr.setFont(f);
    spr.setTextDatum(d);
    spr.setTextColor(c);
    spr.drawString(t, x, y);
}

// text with a degree sign: '`' in t is drawn as a small ring (top left datum)
static void dtext(int x, int y, const char *t, const lgfx::IFont *f, uint16_t c)
{
    char part[64];
    spr.setFont(f);
    int ring = spr.fontHeight() / 9 > 1 ? spr.fontHeight() / 9 : 1;   // the ring grows with the font
    for (;;) {
        const char *q = strchr(t, '`');
        int n = q ? (int)(q - t) : (int)strlen(t);
        if (n > 63) n = 63;
        memcpy(part, t, n);
        part[n] = 0;
        text(x, y, part, f, c);
        x += spr.textWidth(part);
        if (!q) return;
        spr.drawCircle(x + ring + 1, y + ring + 1, ring, c);
        x += 2 * ring + 4;
        t = q + 1;
    }
}

static const int CX = 110, CY = 134, R = 92;   // the sky: the horizon's circle, north up

static void sky()
{
    for (int e = 0; e < 90; e += 30) spr.drawCircle(CX, CY, R * (90 - e) / 90, col::LINE);
    spr.drawFastHLine(CX - R, CY, 2 * R + 1, col::LINE);
    spr.drawFastVLine(CX, CY - R, 2 * R + 1, col::LINE);
    text(CX, CY - R - 4, "N", &F::DejaVu9, col::DIM, lgfx::bottom_center);
    text(CX + R + 5, CY, "E", &F::DejaVu9, col::FAINT, lgfx::middle_left);
    text(CX - R - 5, CY, "W", &F::DejaVu9, col::FAINT, lgfx::middle_right);
    text(CX, CY + R + 3, "S", &F::DejaVu9, col::FAINT, lgfx::top_center);
    // the untracked first, then the weak, then the strong (on top)
    int order[GL_MAX_SATS];
    for (int i = 0; i < NSAT; i++) order[i] = i;
    for (int i = 1; i < NSAT; i++)
        for (int j = i; j > 0 && SAT[order[j]].snr < SAT[order[j - 1]].snr; j--) { int t = order[j]; order[j] = order[j - 1]; order[j - 1] = t; }
    static const char SYS[4] = {'G', 'B', 'R', 'E'};
    for (int k = 0; k < NSAT; k++) {
        const GlSat &s = SAT[order[k]];
        if (s.elev < 0 || s.elev > 90) continue;
        float rr = R * (90 - s.elev) / 90.0f, a = s.az2 * 2 * (float)M_PI / 180;
        int x = CX + (int)lroundf(rr * sinf(a)), y = CY - (int)lroundf(rr * cosf(a));
        bool used = s.sys_used & 0x80;
        if (s.snr <= 0) { spr.drawCircle(x, y, 3, col::FAINT); continue; }
        int r = 3 + (s.snr > 50 ? 50 : s.snr) / 12;
        spr.fillCircle(x, y, r, used ? col::TEXT : col::DIM);
        char l[8];
        snprintf(l, sizeof l, "%c%d", SYS[s.sys_used & 3], s.prn);
        text(x + r + 3, y, l, &F::Font0, used ? col::DIM : col::FAINT, lgfx::middle_left);
    }
}

// one reading: a small label, the value big, a line under it
static void tile(int x, int y, const char *label, const char *value, const char *sub, bool lit)
{
    text(x, y, label, &F::DejaVu9, col::FAINT);
    dtext(x, y + 13, value, &F::DejaVu18, lit ? col::TEXT : col::DIM);
    if (sub && *sub) dtext(x, y + 36, sub, &F::DejaVu9, col::DIM);
}

static void draw_more()
{
    char v[40], u[48];
    const int L = 14, Rx = 168;
    int y = 36;
    // the time where you are
    if (!G.have_time) tile(L, y, "TIME", "--:--:--", "waiting for the satellites' clock", false);
    else {
        snprintf(v, sizeof v, "%02d:%02d:%02d", T.lhh, T.lmm, T.lss);
        if (T.have_ldate) snprintf(u, sizeof u, "%s %d %s %d", FUN_WDAY[T.lwday], T.ldd, FUN_MON[(T.lmo + 11) % 12], T.lyy);
        else u[0] = 0;
        tile(L, y, T.have_tz ? "LOCAL TIME" : "UTC (no time zone in Home)", v, u, true);
    }
    // the sun, now and today
    if (T.have_sun) {
        int e = (int)lroundf(T.sun_elev);
        snprintf(v, sizeof v, e >= 0 ? "%d` up %s" : "%d` down %s", e >= 0 ? e : -e, fun_compass(T.sun_az));
        if (T.polar) snprintf(u, sizeof u, "no sunrise or sunset today");
        else snprintf(u, sizeof u, "rises %02d:%02d, sets %02d:%02d", T.rise_min / 60, T.rise_min % 60, T.set_min / 60, T.set_min % 60);
        tile(Rx, y, "THE SUN", v, u, e >= 0);
    } else tile(Rx, y, "THE SUN", "-", "after the first fix", false);
    y += 50;
    // how far
    if (T.have_trip) {
        if (T.trip_m < 1000) snprintf(v, sizeof v, "%.0f m", T.trip_m);
        else snprintf(v, sizeof v, "%.2f km", T.trip_m / 1000);
        snprintf(u, sizeof u, "top speed %.1f km/h", T.top_kmh);
        tile(L, y, "TRIP", v, u, T.trip_m > 0);
        if (T.start_m < 1000) snprintf(v, sizeof v, "%.0f m %s", T.start_m, fun_compass(T.start_bearing));
        else snprintf(v, sizeof v, "%.2f km %s", T.start_m / 1000, fun_compass(T.start_bearing));
        tile(Rx, y, "FROM THE START", v, "where it first got a fix", false);
    } else {
        tile(L, y, "TRIP", "-", "after the first fix", false);
        tile(Rx, y, "FROM THE START", "-", "", false);
    }
    y += 50;
    // height and heading
    if (T.have_alt) {
        snprintf(v, sizeof v, "%.0f m", G.alt);
        snprintf(u, sizeof u, "%.0f to %.0f m seen", T.alt_lo, T.alt_hi);
        tile(L, y, "HEIGHT", v, u, false);
    } else tile(L, y, "HEIGHT", "-", "needs a 3D fix", false);
    if (T.moving) {
        snprintf(v, sizeof v, "%s %.0f`", fun_compass(T.course), T.course);
        snprintf(u, sizeof u, "at %.1f km/h", G.speed_kmh);
        tile(Rx, y, "HEADING", v, u, true);
    } else {
        snprintf(v, sizeof v, G.state == GLS_FIX ? "%.0f m" : "-", T.acc_m);
        snprintf(u, sizeof u, "HDOP %.1f x 2.5 m", G.hdop);
        tile(Rx, y, "WITHIN ABOUT", v, G.state == GLS_FIX ? u : "", false);
    }
    y += 50;
    // where on the radio amateurs' map, and the satellites per system
    tile(L, y, "GRID SQUARE", T.grid[0] ? T.grid : "-", "", false);
    if (T.have_ttff) { snprintf(u, sizeof u, "first fix %d s after start", T.ttff_s); text(L, y + 36, u, &F::DejaVu9, col::DIM); }
    static const char *const NAME[4] = {"GPS", "BDS", "GLO", "GAL"};
    text(Rx, y, "USED / IN VIEW", &F::DejaVu9, col::FAINT);
    int k2 = 0;
    for (int k = 0; k < 4; k++) {
        if (!T.sys_view[k]) continue;
        snprintf(u, sizeof u, "%s %d/%d", NAME[k], T.sys_used[k], T.sys_view[k]);
        text(Rx + (k2 % 2) * 76, y + 14 + (k2 / 2) * 14, u, &F::DejaVu9, T.sys_used[k] ? col::TEXT : col::DIM);
        k2++;
    }
    if (!k2) text(Rx, y + 14, "no satellites yet", &F::DejaVu9, col::DIM);
}

// the compass card, turned so the deck's heading is at the top; the sun and the start on it
static void rose(int cx, int cy, int r)
{
    float h = K.have ? K.heading : 0;
    for (int d = 0; d < 360; d += 5) {
        float a = (d - h) * (float)FUN_RAD, sn = sinf(a), cs = cosf(a);
        int r0 = d % 30 == 0 ? r - 12 : d % 10 == 0 ? r - 7 : r - 4;
        uint16_t c = !K.have ? col::LINE : d % 90 == 0 ? col::TEXT : d % 30 == 0 ? col::DIM : col::FAINT;
        spr.drawLine(cx + (int)lroundf(r0 * sn), cy - (int)lroundf(r0 * cs), cx + (int)lroundf(r * sn), cy - (int)lroundf(r * cs), c);
        if (d % 30 == 0 && d % 90) {
            char n[4];
            snprintf(n, sizeof n, "%d", d);
            text(cx + (int)lroundf((r - 24) * sn), cy - (int)lroundf((r - 24) * cs), n, &F::DejaVu9, K.have ? col::FAINT : col::LINE, lgfx::middle_center);
        }
    }
    static const char *const L[4] = {"N", "E", "S", "W"};
    for (int k = 0; k < 4; k++) {
        float a = (k * 90 - h) * (float)FUN_RAD;
        text(cx + (int)lroundf((r - 26) * sinf(a)), cy - (int)lroundf((r - 26) * cosf(a)), L[k], &F::DejaVu18,
             !K.have ? col::LINE : k ? col::DIM : col::TEXT, lgfx::middle_center);
    }
    if (K.have && have_stats && T.have_sun) {
        float a = (T.sun_az - h) * (float)FUN_RAD;
        int x = cx + (int)lroundf((r - 50) * sinf(a)), y = cy - (int)lroundf((r - 50) * cosf(a));
        spr.fillCircle(x, y, 6, T.sun_elev > 0 ? col::TEXT : col::FAINT);
        text(x, y + 9, "sun", &F::Font0, col::FAINT, lgfx::top_center);
    }
    if (K.have && have_stats && T.have_start && T.start_m > 15) {
        float a = (T.start_bearing + 180 - h) * (float)FUN_RAD;
        int x = cx + (int)lroundf((r - 50) * sinf(a)), y = cy - (int)lroundf((r - 50) * cosf(a));
        spr.fillRect(x - 4, y - 4, 9, 9, col::DIM);
        text(x, y + 8, "start", &F::Font0, col::FAINT, lgfx::top_center);
    }
    spr.fillTriangle(cx - 7, cy - r - 9, cx + 7, cy - r - 9, cx, cy - r + 2, col::TEXT);   // the top of the deck
}

static void draw_compass()
{
    char b[40];
    rose(CX, CY + 2, R);
    const int X = 222;
    if (!have_cmp || !K.have) {
        text(X, 40, "---", &F::DejaVu40, col::FAINT);
        text(X, 92, "no north yet:", &F::DejaVu9, col::DIM);
        text(X, 106, "walk a few steps", &F::DejaVu9, col::DIM);
        text(X, 120, "with the deck", &F::DejaVu9, col::DIM);
        text(X, 134, "facing ahead", &F::DejaVu9, col::DIM);
    } else {
        snprintf(b, sizeof b, "%d`", (int)lroundf(K.heading) % 360);
        dtext(X, 38, b, &F::DejaVu40, col::TEXT);
        text(X, 82, fun_compass(K.heading), &F::DejaVu18, col::DIM);
        if (K.moving) snprintf(b, sizeof b, "GPS course");
        else if (K.age_s < 60) snprintf(b, sizeof b, "%s, %us ago", HS_NAME[K.src], (unsigned)K.age_s);
        else snprintf(b, sizeof b, "%s, %um ago", HS_NAME[K.src], (unsigned)(K.age_s / 60));
        text(X, 110, b, &F::DejaVu9, col::DIM);
        snprintf(b, sizeof b, "good to %d`", K.err);
        dtext(X, 124, b, &F::DejaVu9, col::FAINT);
        int y = 146;
        if (have_stats && T.have_sun) {
            text(X, y, T.sun_elev > 0 ? "SUN" : "SUN (down)", &F::DejaVu9, col::FAINT);
            text(X, y + 12, cmp_rel(T.sun_az, K.heading), &F::DejaVu12, col::TEXT);
            y += 32;
        }
        if (have_stats && T.have_start && T.start_m > 15) {
            if (T.start_m < 1000) snprintf(b, sizeof b, "START, %.0f m", T.start_m);
            else snprintf(b, sizeof b, "START, %.1f km", T.start_m / 1000);
            text(X, y, b, &F::DejaVu9, col::FAINT);
            text(X, y + 12, cmp_rel(T.start_bearing + 180, K.heading), &F::DejaVu12, col::TEXT);
        }
    }
    text(8, 236, K.imu || !have_cmp ? "N: facing north   S: sun sight   (Cardputer keys)" : "no gyro: the GPS course only",
         &F::Font0, col::FAINT, lgfx::bottom_left);
}

static void draw()
{
    spr.fillScreen(col::BG);
    char b[48];
    text(12, 9, "GPS", &F::DejaVu12, col::TEXT);
    if (!have) {
        text(160, 110, "GPS", &F::DejaVu18, col::TEXT, lgfx::middle_center);
        text(160, 136, "waiting for Core 1...", &F::DejaVu12, col::DIM, lgfx::middle_center);
        return;
    }
    if (page == P_COMPASS) text(308, 11, "compass   tap for more", &F::DejaVu9, col::FAINT, lgfx::top_right);
    else if (page == P_MORE) text(308, 11, "tap for the sky", &F::DejaVu9, col::FAINT, lgfx::top_right);
    else if (G.state != GLS_LOOKING) {
        snprintf(b, sizeof b, "G%d  %u baud  %u sentences", G.pin, (unsigned)G.baud, (unsigned)G.good);
        text(308, 11, b, &F::DejaVu9, col::FAINT, lgfx::top_right);
    }
    spr.drawFastHLine(0, 28, 320, col::LINE);
    if (page == P_COMPASS) { draw_compass(); return; }
    if (page == P_MORE) {
        if (have_stats) draw_more();
        return;
    }
    sky();
    text(8, 236, "tap for the compass", &F::Font0, col::FAINT, lgfx::bottom_left);

    const int X = 222;
    int y = 40;
    if (G.state == GLS_LOOKING) {
        text(X, y, "Listening", &F::DejaVu18, col::TEXT);
        snprintf(b, sizeof b, "G%d, %u baud", G.pin, (unsigned)G.baud);
        text(X, y + 28, b, &F::DejaVu9, col::DIM);
        text(X, y + 44, "no NMEA yet", &F::DejaVu9, col::FAINT);
        text(CX, CY, "no module heard", &F::DejaVu12, col::FAINT, lgfx::middle_center);
        return;
    }
    bool fix = G.state == GLS_FIX;
    text(X, y, fix ? (G.fix_type == 2 ? "2D fix" : "3D fix") : "No fix", &F::DejaVu18, col::TEXT);
    y += 30;
    if (fix) {
        snprintf(b, sizeof b, "%.6f %c", fabs(G.lat), G.lat < 0 ? 'S' : 'N');
        text(X, y, b, &F::DejaVu12, col::TEXT);
        snprintf(b, sizeof b, "%.6f %c", fabs(G.lon), G.lon < 0 ? 'W' : 'E');
        text(X, y + 16, b, &F::DejaVu12, col::TEXT);
        y += 40;
        if (G.have_alt) { snprintf(b, sizeof b, "%.0f m up", G.alt); text(X, y, b, &F::DejaVu9, col::DIM); }
        if (G.have_speed) { snprintf(b, sizeof b, "%.1f km/h", G.speed_kmh); text(X, y + 14, b, &F::DejaVu9, col::DIM); }
        snprintf(b, sizeof b, "HDOP %.1f", G.hdop);
        text(X, y + 28, b, &F::DejaVu9, col::DIM);
        y += 50;
    } else {
        text(X, y, G.heard ? "keep it under" : "take it outside,", &F::DejaVu9, col::DIM);
        text(X, y + 14, G.heard ? "open sky" : "antenna up", &F::DejaVu9, col::DIM);
        y += 40;
        snprintf(b, sizeof b, "best %d dB", G.best);
        text(X, y, b, &F::DejaVu9, col::DIM);
        y += 30;
    }
    snprintf(b, sizeof b, "%d of %d used", G.used, G.inview);
    text(X, y, b, &F::DejaVu9, fix ? col::TEXT : col::DIM);
    snprintf(b, sizeof b, "%d heard", G.heard);
    text(X, y + 14, b, &F::DejaVu9, col::DIM);
    if (G.antenna == GLA_OPEN || G.antenna == GLA_SHORT) text(X, y + 28, G.antenna == GLA_OPEN ? "antenna open" : "antenna short", &F::DejaVu9, col::TEXT);
    else if (G.antenna == GLA_OK) text(X, y + 28, "antenna OK", &F::DejaVu9, col::FAINT);
    if (G.have_time && have_stats && T.have_local) {
        snprintf(b, sizeof b, "%02d:%02d:%02d", T.lhh, T.lmm, T.lss);
        text(X, 220, b, &F::DejaVu18, col::TEXT, lgfx::bottom_left);
        snprintf(b, sizeof b, "local, %02d:%02d UTC", G.hh, G.mm);
        text(X, 224, b, &F::DejaVu9, col::FAINT);
    } else if (G.have_time) {
        snprintf(b, sizeof b, "%02d:%02d:%02d", G.hh, G.mm, G.ss);
        text(X, 228, b, &F::DejaVu18, col::TEXT, lgfx::bottom_left);
        text(312, 228, "UTC", &F::DejaVu9, col::FAINT, lgfx::bottom_right);
    }
}

void setup()
{
    setCpuFrequencyMhz(240);
    s3link.begin(Serial, cyds3::LINK_BAUD, 4096);
    cyds3::begin(tft, 190);
    spr.setColorDepth(16);
    spr.setPsram(true);
    spr.createSprite(cyds3::W, cyds3::H);
    draw();
    spr.pushSprite(0, 0);
    dirty = false;
}

void loop()
{
    static uint32_t last_req, last_draw;
    poll_link();
    static bool down;
    bool d = cyds3::read_touch(tft).n > 0;
    if (d && !down && have) { page = (page + 1) % P_COUNT; dirty = true; }
    down = d;
    if (!have || millis() - heard_at > 3000) {
        if (have) { have = false; dirty = true; }   // the Cardputer went quiet
        s3link.try_other(Serial, cyds3::LINK_BAUD);   // nothing heard yet: maybe the wires are the other way round
        if (millis() - last_req > 400) { last_req = millis(); send(GL_REQ); }
    }
    if (dirty && millis() - last_draw > (page == P_COMPASS ? 40u : 100u)) {
        dirty = false;
        last_draw = millis();
        draw();
        spr.pushSprite(0, 0);
    }
    delay(5);
}
