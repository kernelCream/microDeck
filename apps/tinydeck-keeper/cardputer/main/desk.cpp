#include "desk.h"
#include "game.h"
#include "lcd.h"
#include "gfx.h"
#include "board.h"
#include "wire.h"
#include "hw.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

namespace desk {
namespace {

using game::W;
Surface s_surf(LCD_W, LCD_H, 15);
int s_page = PG_DESK, s_sel = 0;
char s_status[80] = "Welcome, keeper. ` menu, Tab pages.";
int s_status_kind = 0;
uint32_t s_status_at;

// a lamplit palette
const uint16_t BG = rgb(16, 18, 26), CARD = rgb(30, 33, 44), CARD2 = rgb(44, 46, 60), LINE = rgb(64, 66, 80);
const uint16_t TEXT = rgb(238, 230, 212), DIM = rgb(150, 144, 130), FAINT = rgb(96, 94, 92);
const uint16_t AMBER = rgb(255, 188, 84), GOOD = rgb(130, 206, 120), WARN = rgb(244, 112, 82), BLUE = rgb(120, 176, 236);

void bar(Gfx &g, int x, int y, int w, float v, uint16_t c)
{
    if (v < 0) v = 0;
    if (v > 1) v = 1;
    g.round(x, y, w, 6, 3, CARD2);
    int fw = (int)((w - 2) * v + 0.5f);
    if (fw > 0) g.round(x + 1, y + 1, fw, 4, 2, c);
}
void flame(Gfx &g, int x, int y, bool lit)
{
    uint16_t c = lit ? AMBER : FAINT;
    g.circle(x, y + 3, 3, c);
    g.tri(x - 3, y + 3, x + 3, y + 3, x, y - 5, c);
    if (lit) g.circle(x, y + 3, 1, rgb(255, 244, 200));
}
void arrow(Gfx &g, int x, int y, float tr, uint16_t c)   // the barometer's trend
{
    if (tr > 0.6f) g.tri(x - 3, y + 2, x + 3, y + 2, x, y - 3, c);
    else if (tr < -0.6f) g.tri(x - 3, y - 2, x + 3, y - 2, x, y + 3, c);
    else g.tri(x - 2, y - 3, x - 2, y + 3, x + 3, y, c);
}

void top_bar(Gfx &g)
{
    g.fill(0, 0, LCD_W, 16, rgb(24, 26, 36));
    char b[48];
    snprintf(b, sizeof b, "Day %d", game::day());
    g.text(4, 8, b, &F::Font0, DIM, lgfx::middle_left);
    g.text(42, 8, game::clock_str(), &F::Font2, W.rest ? BLUE : TEXT, lgfx::middle_left);
    if (W.rest) g.text(84, 8, "resting", &F::Font0, BLUE, lgfx::middle_left);
    else if (W.paused) g.text(84, 8, "paused", &F::Font0, WARN, lgfx::middle_left);
    // the weather instruments
    snprintf(b, sizeof b, "%s %d", game::wind_name(W.wdir), game::beaufort(W.wind));
    g.text(LCD_W - 4, 8, b, &F::Font0, DIM, lgfx::middle_right);
    snprintf(b, sizeof b, "%.0f", W.P);
    g.text(LCD_W - 34, 8, b, &F::Font0, TEXT, lgfx::middle_right);
    arrow(g, LCD_W - 28, 8, game::trend3h(), game::trend3h() < -1.5f ? WARN : DIM);
    if (!wire::connected()) g.text(LCD_W - 62, 8, "no view", &F::Font0, WARN, lgfx::middle_right);
}

void foot(Gfx &g)
{
    g.fill(0, LCD_H - 13, LCD_W, 13, rgb(22, 24, 32));
    uint16_t c = s_status_kind == 1 ? GOOD : s_status_kind == 2 ? WARN : DIM;
    // long lines scroll
    int n = (int)strlen(s_status);
    const int MAXC = 39;
    const char *p = s_status;
    if (n > MAXC) {
        int over = n - MAXC;
        int t = (int)((hw::millis() - s_status_at) / 250) - 8;
        if (t < 0) t = 0;
        int k = t % (over + 16);
        if (k > over) k = over;
        p += k;
    }
    char b[MAXC + 1];
    strncpy(b, p, MAXC);
    b[MAXC] = 0;
    g.text(4, LCD_H - 6, b, &F::Font0, c, lgfx::middle_left);
}

// ---- the desk: the lamp room on the left, tonight's duties on the right
struct Duty { char key; char text[30]; int urgency; };   // urgency 0 done/quiet .. 3 now
int duties(Duty *d)
{
    int n = 0;
    float h = game::hour();
    bool dusk = h >= 17.5f || h < 6;
    if (!W.lamp && dusk) { d[n] = {'L', "Light the lamp", h >= 18.25f || h < 6 ? 3 : 2}; n++; }
    else if (W.lamp && h >= 6 && h < 17) { d[n] = {'L', "Put out the lamp", 2}; n++; }
    else if (!W.lamp) { d[n] = {'L', "Light up at 18:00", 0}; n++; }
    if (W.lamp && W.weight < 0.5f) { d[n] = {'W', "Wind the clockwork", W.weight < 0.15f ? 3 : 1}; n++; }
    if (!W.lamp && W.oil < 12) { d[n] = {'O', "Fill the lamp", dusk ? 3 : 1}; n++; }
    if (!W.lamp && W.soot > 0.25f) { d[n] = {'C', "Clean the lens", W.soot > 0.6f ? 2 : 1}; n++; }
    int due = game::reading_due();
    if (due >= 0) { d[n] = {'K', "", 3}; snprintf(d[n].text, sizeof d[n].text, "Weather reading %02d:00", due * 4); n++; }
    else { d[n] = {'K', "", 0}; snprintf(d[n].text, sizeof d[n].text, "Next reading %02d:00", game::next_reading_hour()); n++; }
    if (W.fog > 0.35f && !W.horn) { d[n] = {'F', "Sound the fog signal", 3}; n++; }
    else if (W.horn && W.fog < 0.2f) { d[n] = {'F', "Stop the fog signal", 1}; n++; }
    if (W.letter_new) { d[n] = {'J', "A letter came", 1}; n++; }
    // urgent first
    for (int i = 1; i < n; i++)
        for (int j = i; j > 0 && d[j].urgency > d[j - 1].urgency; j--) { Duty t = d[j]; d[j] = d[j - 1]; d[j - 1] = t; }
    return n;
}

void page_desk(Gfx &g)
{
    char b[48];
    // the lamp room
    g.round(2, 18, 112, 102, 5, CARD);
    flame(g, 12, 28, W.lamp);
    g.text(22, 28, W.lamp ? (game::lens_turning() ? "Lit, turning" : "Lit, STOPPED") : "Lamp out", &F::Font2,
           W.lamp ? (game::lens_turning() ? AMBER : WARN) : DIM, lgfx::middle_left);
    int y = 42;
    snprintf(b, sizeof b, "Oil  %.1f h", W.oil);
    g.text(8, y, b, &F::Font0, TEXT);
    bar(g, 8, y + 9, 100, W.oil / 14, W.oil < 2 ? WARN : AMBER);
    y += 20;
    snprintf(b, sizeof b, "Weights  %.0f%%", W.weight * 100);
    g.text(8, y, b, &F::Font0, TEXT);
    bar(g, 8, y + 9, 100, W.weight, W.weight < 0.15f ? WARN : BLUE);
    y += 20;
    g.text(8, y, W.soot < 0.2f ? "Lens  bright" : W.soot < 0.5f ? "Lens  smoky" : "Lens  sooty", &F::Font0, W.soot > 0.6f ? WARN : TEXT);
    bar(g, 8, y + 9, 100, 1 - W.soot, W.soot > 0.6f ? WARN : GOOD);
    y += 20;
    g.text(8, y, W.horn ? "Fog signal  ON" : "Fog signal  off", &F::Font0, W.horn ? AMBER : DIM);
    // duties
    g.round(117, 18, 121, 102, 5, CARD);
    g.text(123, 25, "Tonight", &F::Font0, AMBER, lgfx::middle_left);
    Duty d[10];
    int n = duties(d);
    for (int i = 0; i < n && i < 7; i++) {
        int yy = 36 + i * 12;
        uint16_t c = d[i].urgency >= 3 ? WARN : d[i].urgency == 2 ? AMBER : d[i].urgency == 1 ? TEXT : FAINT;
        g.round(121, yy - 5, 11, 10, 2, d[i].urgency >= 2 ? CARD2 : CARD);
        char k[2] = {d[i].key, 0};
        g.text(126, yy, k, &F::Font0, c, lgfx::middle_center);
        g.text(135, yy, d[i].text, &F::Font0, c, lgfx::middle_left);
    }
}

// ---- the log: today's readings
void page_log(Gfx &g)
{
    char b[48];
    g.round(2, 18, LCD_W - 4, 102, 5, CARD);
    g.text(8, 25, "Time  Sky      Wind  hPa   Fcst", &F::Font0, AMBER, lgfx::middle_left);
    static const char *const FC[3] = {"better", "same", "worse"};
    for (int s = 0; s < 6; s++) {
        const game::Reading &r = W.log[s];
        int y = 37 + s * 11;
        snprintf(b, sizeof b, "%02d:00", s * 4);
        g.text(8, y, b, &F::Font0, DIM, lgfx::middle_left);
        if (!r.done || r.baro == 0) { g.text(44, y, s == game::reading_due() ? "due now (K)" : "-", &F::Font0, s == game::reading_due() ? WARN : FAINT, lgfx::middle_left); continue; }
        g.text(44, y, game::sky_name(r.sky_said), &F::Font0, r.sky_said == r.sky_true ? GOOD : WARN, lgfx::middle_left);
        snprintf(b, sizeof b, "%s %d", game::wind_name(r.wind_dir), game::beaufort(r.wind_kt));
        g.text(98, y, b, &F::Font0, TEXT, lgfx::middle_left);
        snprintf(b, sizeof b, "%.0f", r.baro);
        g.text(134, y, b, &F::Font0, TEXT, lgfx::middle_left);
        g.text(170, y, FC[r.fc_said % 3], &F::Font0, r.fc_ok < 0 ? DIM : r.fc_ok ? GOOD : WARN, lgfx::middle_left);
    }
    if (W.owned[game::IT_BAROGRAPH]) {   // the barograph's trace: the last 24 hours
        int x0 = 8, y0 = 101, w = LCD_W - 16, h = 16;
        g.fill(x0, y0, w, h, CARD2);
        float lo = 1e9f, hi = -1e9f;
        for (float v : W.barograph) { lo = fminf(lo, v); hi = fmaxf(hi, v); }
        if (hi - lo < 8) { float m = (hi + lo) / 2; lo = m - 4; hi = m + 4; }
        int px = -1, py = 0;
        for (int i = 0; i < 48; i++) {
            float v = W.barograph[(W.baro_i + i) % 48];
            int x = x0 + i * (w - 1) / 47, y = y0 + h - 1 - (int)((v - lo) / (hi - lo) * (h - 1));
            if (px >= 0) g.line(px, py, x, y, AMBER);
            px = x; py = y;
        }
    } else
        g.text(8, 108, "Look at the sky on the big screen,", &F::Font0, FAINT, lgfx::middle_left),
        g.text(8, 117, "read the glass, and guess tomorrow.", &F::Font0, FAINT, lgfx::middle_left);
}

// ---- the journal and the keeper's standing
void page_journal(Gfx &g)
{
    char b[64];
    g.round(2, 18, LCD_W - 4, 102, 5, CARD);
    int stars = (int)(W.rep / 20 + 0.5f);
    g.text(8, 25, "Standing", &F::Font0, AMBER, lgfx::middle_left);
    for (int i = 0; i < 5; i++) {
        int x = 64 + i * 10, y = 25;
        uint16_t c = i < stars ? AMBER : CARD2;
        g.tri(x - 4, y - 1, x + 4, y - 1, x, y + 4, c);
        g.tri(x - 3, y + 4, x + 3, y + 4, x, y - 4, c);
    }
    snprintf(b, sizeof b, "nights %d  ships %d", W.nights, W.helped);
    g.text(LCD_W - 8, 25, b, &F::Font0, DIM, lgfx::middle_right);
    for (int i = 0; i < W.journal_n && i < 7; i++) g.text(8, 38 + i * 11, W.journal[i], &F::Font0, i == 0 ? TEXT : DIM, lgfx::middle_left);
    if (W.letter_new) g.text(LCD_W - 8, 113, "J: read the new letter", &F::Font0, AMBER, lgfx::middle_right);
    else g.text(LCD_W - 8, 113, "J: read the last letter", &F::Font0, FAINT, lgfx::middle_right);
}

// ---- the stores and the order book
void page_stores(Gfx &g)
{
    char b[64];
    g.round(2, 18, LCD_W - 4, 102, 5, CARD);
    int next = (game::day() / 4 + 1) * 4;
    if (game::day() % 4 == 0 && game::hour() < 9) next = game::day();
    snprintf(b, sizeof b, "%d s  (+%d at the boat)  oil %.0f h", (int)W.coins, (int)W.owed, W.stock);
    g.text(8, 25, b, &F::Font0, AMBER, lgfx::middle_left);
    snprintf(b, sizeof b, "boat: day %d", next);
    g.text(LCD_W - 8, 25, b, &F::Font0, DIM, lgfx::middle_right);
    for (int i = 0; i < game::IT_N; i++) {
        int y = 37 + i * 10;
        bool on = i == s_sel;
        if (on) g.round(5, y - 5, LCD_W - 10, 10, 3, CARD2);
        const char *st = W.owned[i] && i ? "have" : W.ordered[i] ? "ordered" : "";
        g.text(10, y, game::item_name(i), &F::Font0, (W.owned[i] && i) ? FAINT : on ? TEXT : DIM, lgfx::middle_left);
        snprintf(b, sizeof b, "%s %3d s", st, game::price(i));
        g.text(LCD_W - 10, y, b, &F::Font0, W.ordered[i] ? GOOD : on ? AMBER : FAINT, lgfx::middle_right);
    }
    g.text(8, 113, game::item_note(s_sel), &F::Font0, DIM, lgfx::middle_left);
}

void draw(Gfx &g)
{
    g.fill(0, 0, LCD_W, LCD_H, BG);
    top_bar(g);
    switch (s_page) {
        case PG_DESK: page_desk(g); break;
        case PG_LOG: page_log(g); break;
        case PG_JOURNAL: page_journal(g); break;
        default: page_stores(g); break;
    }
    // the page tabs
    for (int i = 0; i < PG_N; i++) g.fill(LCD_W / 2 - 22 + i * 12, 121, 8, 1, i == s_page ? AMBER : LINE);
    foot(g);
}

void push(const std::function<void(Gfx &)> &d, bool force)
{
    s_surf.render(d, 0, LCD_H, force, [] { lcd::lock(); }, [] { lcd::unlock(); });
}

}  // namespace

void init() { s_surf.begin(&lcd::dev()); }
void invalidate() { s_surf.invalidate(); }
void render() { push(draw, false); }
void next_page() { s_page = (s_page + 1) % PG_N; }
int page() { return s_page; }
void status(int kind, const char *text)
{
    strncpy(s_status, text, sizeof s_status - 1);
    s_status[sizeof s_status - 1] = 0;
    s_status_kind = kind;
    s_status_at = hw::millis();
}

bool key(const kbd::Event &e)
{
    if (s_page != PG_STORES) return false;
    if (e.nav == kbd::N_UP) { s_sel = (s_sel + game::IT_N - 1) % game::IT_N; return true; }
    if (e.nav == kbd::N_DOWN) { s_sel = (s_sel + 1) % game::IT_N; return true; }
    if (e.nav == kbd::N_OK) {
        const char *r = game::order(s_sel);
        if (r) status(0, r);
        return true;
    }
    return false;
}

// ---- K: the weather reading, written up from the instruments and what you see
void reading_dialog()
{
    int slot = game::reading_due();
    if (slot < 0) {
        char b[64];
        snprintf(b, sizeof b, "The next reading is at %02d:00.", game::next_reading_hour());
        status(0, b);
        return;
    }
    int sky = game::SKY_FAIR, fc = game::FC_SAME, field = 0;
    kbd::flush_events();
    for (;;) {
        push([&](Gfx &g) {
            draw(g);
            g.round(10, 20, LCD_W - 20, 100, 6, CARD2);
            g.frame(10, 20, LCD_W - 20, 100, 6, AMBER);
            char b[64];
            snprintf(b, sizeof b, "Weather reading, %02d:00", slot * 4);
            g.text(18, 29, b, &F::Font2, AMBER, lgfx::middle_left);
            float tr = game::trend3h();
            snprintf(b, sizeof b, "Glass  %.0f hPa, %s %.1f", W.P, tr > 0.6f ? "rising" : tr < -0.6f ? "falling" : "steady", fabsf(tr));
            g.text(18, 45, b, &F::Font0, TEXT, lgfx::middle_left);
            snprintf(b, sizeof b, "Wind   %s, force %d", game::wind_name(W.wdir), game::beaufort(W.wind));
            g.text(18, 56, b, &F::Font0, TEXT, lgfx::middle_left);
            static const char *const FC[3] = {"Better", "Same", "Worse"};
            g.round(16, 64 + field * 16, LCD_W - 32, 15, 4, CARD);
            snprintf(b, sizeof b, "Sky       <  %s  >", game::sky_name(sky));
            g.text(22, 72, b, &F::Font2, field == 0 ? TEXT : DIM, lgfx::middle_left);
            snprintf(b, sizeof b, "Forecast  <  %s  >", FC[fc]);
            g.text(22, 88, b, &F::Font2, field == 1 ? TEXT : DIM, lgfx::middle_left);
            g.text(LCD_W / 2, 110, "look out at the sky  -  Enter writes it", &F::Font0, FAINT, lgfx::middle_center);
        }, false);
        kbd::Event e;
        if (!kbd::next_event(&e, 60)) continue;
        if (e.nav == kbd::N_UP || e.nav == kbd::N_DOWN) field ^= 1;
        else if (e.nav == kbd::N_LEFT || e.nav == kbd::N_RIGHT) {
            int d = e.nav == kbd::N_LEFT ? -1 : 1;
            if (field == 0) sky = (sky + game::SKY_N + d) % game::SKY_N;
            else fc = (fc + 3 + d) % 3;
        } else if (e.nav == kbd::N_OK) {
            const char *r = game::write_reading(slot, sky, fc);
            if (r) status(0, r);
            break;
        } else if (e.nav == kbd::N_BACK || e.key == kbd::K_K) break;
    }
    s_surf.invalidate();
}

void letter_view()
{
    const char *t = game::letter(W.letters);
    W.letter_new = 0;
    kbd::flush_events();
    push([&](Gfx &g) {
        g.fill(0, 0, LCD_W, LCD_H, rgb(236, 226, 200));   // paper
        g.fill(0, 0, LCD_W, 2, rgb(200, 180, 140));
        int y = 10;
        const char *p = t;
        while (*p && y < LCD_H - 8) {
            const char *e = strchr(p, '\n');
            int n = e ? (int)(e - p) : (int)strlen(p);
            char line[48];
            if (n > 47) n = 47;
            memcpy(line, p, n);
            line[n] = 0;
            g.text(10, y, line, &F::Font0, rgb(50, 40, 30), lgfx::middle_left);
            y += 13;
            p += n + (e ? 1 : 0);
            if (!e) break;
        }
        g.text(LCD_W - 6, LCD_H - 6, "any key", &F::Font0, rgb(150, 130, 100), lgfx::middle_right);
    }, true);
    kbd::Event e;
    while (!kbd::next_event(&e, 100)) {}
    s_surf.invalidate();
}

void help()
{
    kbd::flush_events();
    push([](Gfx &g) {
        g.fill(0, 0, LCD_W, LCD_H, BG);
        g.fill(0, 0, LCD_W, 14, rgb(24, 26, 36));
        g.text(6, 7, "The keeper's keys", &F::Font2, AMBER, lgfx::middle_left);
        static const char *const L[][2] = {
            {"L", "light / put out the lamp"}, {"W", "wind the clockwork (tap, tap)"}, {"O / C", "fill the lamp / clean the lens"},
            {"F", "fog signal on / off"}, {"K", "weather reading (when the bell rings)"}, {"H", "signal a passing ship"},
            {"Z", "rest until something happens"}, {"V  ; . , /", "view  /  look around"}, {"Tab  J  `", "pages  letter  menu"},
        };
        for (int i = 0; i < 9; i++) {
            g.text(6, 18 + i * 13, L[i][0], &F::Font0, AMBER);
            g.text(74, 18 + i * 13, L[i][1], &F::Font0, TEXT);
        }
    }, true);
    kbd::Event e;
    while (!kbd::next_event(&e, 100)) {}
    s_surf.invalidate();
}

}  // namespace desk
