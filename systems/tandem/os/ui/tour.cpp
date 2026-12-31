#include "tour.h"
#include "wall.h"
#include "os.h"
#include "net.h"
#include <math.h>
#include <string.h>
#include <algorithm>

namespace tour {
using namespace wm;
namespace {
enum Step { WELCOME, SCREENS, MOVE, MODS, OPEN, SWITCH, CLOSE, HOME, TOUCH, POWER, END, STEPS };
struct Text { const char *title, *text; };
const Text T[STEPS] = {
    {"Welcome to Tandem", "Two screens that are one small computer. This shows you round in two minutes, and you try everything as you go."},
    {"Two screens", "The lower one always shows what the keys do right now. Stuck? Look down."},
    {"Moving around", "The arrows are the keys ; , . and /. Go to the star and press Enter to open it, then Del to go back."},
    {"Four keys to hold", "Hold each of them for a moment and look down: the lower screen shows what it can do."},
    {"Every app", "Tap Opt and let go. Then type the first letters of the app you want, and press Enter."},
    {"Switching apps", "Hold Alt and press Enter. Enter again goes on to the next. Let go of Alt, and you're there."},
    {"Closing an app", "Hold Alt and press Del, the backspace key at the top right."},
    {"Going home", "Press Esc. Your apps stay open, just as you left them. While you're typing, hold it instead."},
    {"With a finger", "Try these here. The X at the top right closes an app, and its name shows all that are open."},
    {"On and off", "G0 is the button on the side."},
    {"That's all of it", "It's in Help whenever you want to look again."},
};

int s_step;
uint32_t s_in;           // when this step came up
uint32_t s_bits;         // what has been tried on it
uint32_t s_at;           // when the last thing happened, for what moves
int s_sel, s_picks;
bool s_alt;
std::string s_typed;
Done s_done;
int s_dx, s_dy;          // where the finger went down

constexpr int NEED[STEPS] = {0, 0, 7, 15, 3, 1, 1, 1, 7, 0, 0};
bool complete() { return (s_bits & (uint32_t)NEED[s_step]) == (uint32_t)NEED[s_step]; }
void go(int to)
{
    if (to >= STEPS) { s_done = YES; return; }
    s_step = to < 0 ? 0 : to;
    s_in = s_at = os::millis();
    s_bits = 0, s_sel = 0, s_picks = 0, s_alt = false, s_typed.clear();
}
void did(uint32_t bits) { if ((s_bits & bits) != bits) s_bits |= bits, s_at = os::millis(); }

Color ink(int fade = 0) { return mix(th.dark ? (Color)0xFFFF : hex(0x0E1630), th.dark ? hex(0x1A1C34) : (Color)0xFFFF, fade); }
Color veil() { return 0xFFFF; }
int thin() { return th.dark ? 4 : 18; }

float ease(uint32_t since, uint32_t ms)
{
    const uint32_t t = os::millis() - since;
    if (t >= ms) return 1;
    const float x = 1 - (float)t / (float)ms;
    return 1 - x * x * x;
}

// Keys as they look on the keyboard, side by side; the ones that were pressed turn green.
int caps(Gfx &g, int cx, int y, std::vector<std::pair<const char *, bool>> v, bool plus = true)
{
    int w = 0;
    for (auto &k : v) w += std::max(28, text_w(k.first, F12B) + 18) + (plus ? 20 : 6);
    w -= plus ? 20 : 6;
    int x = cx - w / 2;
    for (size_t i = 0; i < v.size(); i++) {
        const int kw = std::max(28, text_w(v[i].first, F12B) + 18);
        const Rect r = {x, y, kw, 26};
        g.round({r.x, r.y + 2, r.w, r.h}, 7, 0, 10);
        if (v[i].second) g.round_grad(r, 7, 0x5BE08A, 0x23A55A); else g.round_grad(r, 7, 0xFFFFFF, 0xDCE2F2);
        g.text_in(r, v[i].first, F12B, v[i].second ? (Color)0xFFFF : hex(0x17203A), CENTER);
        x += kw;
        if (plus && i + 1 < v.size()) g.text_in({x, y, 20, 26}, "+", F12B, ink(8), CENTER);
        x += plus ? 20 : 6;
    }
    return w;
}
// A small window of an app.
void window(Gfx &g, Rect r, const AppInfo *a, bool lit)
{
    if (r.w < 12 || r.h < 12) return;
    g.shadow(r, 8, 6);
    g.round(r, 8, lit ? hex(0x4F8DFF) : th.panel);
    g.round(r.in(lit ? 2 : 0), 7, th.panel);
    if (!a || r.w < 40) return;
    g.icon(r.x + 6, r.y + 4, a->icon, app_ink(a));
    g.text(r.x + 25, r.y + 5, a->name, F10, th.text, r.w - 30);
    g.hline(r.x + 4, r.y + 22, r.w - 8, th.line);
    static const uint8_t W[] = {60, 82, 44, 70, 54, 76};
    for (int i = 0, y = r.y + 30; y < r.b() - 8; i++, y += 9) g.round({r.x + 8, y, (r.w - 16) * W[i % 6] / 100, 3}, 1, i % 3 ? th.press : app_ink(a), 26);
}
const AppInfo *app(const char *id) { const AppInfo *a = find_app(id); return a ? a : first_app(); }
void tick_at(Gfx &g, int x, int y, bool on)
{
    if (on) { g.circle((float)x + 8, (float)y + 8, 8, hex(0x2FB566)); g.icon(x, y, I_CHECK, 0xFFFF); }
    else g.round({x, y, 16, 16}, 8, veil(), thin() * 2);
}
// The home screen, small.
void little_home(Gfx &g, Rect r, int dots)
{
    g.shadow(r, 10, 6);
    g.round_grad(r, 10, 0x2A3FC8, 0xE0559A);
    g.text_in({r.x, r.y + (r.h < 60 ? 2 : 6), r.w, 26}, "12:30", r.h < 60 ? F16 : F20, 0xFFFF, CENTER);
    const auto d = dock();
    const int n = std::min<int>(6, (int)d.size()), cw = (r.w - 16) / 6;
    const Rect bar = {r.x + 6, r.b() - cw - 8, r.w - 12, cw + 2};
    g.round(bar, 8, 0xFFFF, 8);
    for (int i = 0; i < n; i++) {
        const Rect t = {bar.x + 3 + i * cw, bar.y + 2, cw - 4, cw - 4};
        const AppInfo *a = d[(size_t)i];
        g.tile(t, a->icon, a->color);
        if (dots >> i & 1) g.round({t.cx() - 4, bar.b() + 1, 8, 2}, 1, 0xFFFF);
    }
}

void picture(Gfx &g, Rect r)
{
    const uint32_t now = os::millis();
    const bool ok = complete() && NEED[s_step];
    switch (s_step) {
        case WELCOME: {
            const auto v = apps();
            for (int i = 0; i < 7 && i < (int)v.size(); i++) {   // the apps drop in one after another
                const uint32_t t0 = s_in + (uint32_t)i * 70;
                if ((int32_t)(now - t0) < 0) continue;
                const float e = ease(t0, 380);
                g.tile({r.x + 10 + i * 41, r.y + 26 + (int)((1 - e) * 40) - (int)(10 * sinf((float)i * 1.05f)), 36, 36}, v[(size_t)i]->icon, v[(size_t)i]->color);
            }
            break;
        }
        case SCREENS: {
            const Rect a = {r.cx() - 100, r.y - 2, 84, 56}, b = {a.x + 10, a.b() + 6, 64, 34};
            g.shadow({a.x - 5, a.y - 4, a.w + 10, 104}, 11, 6);
            g.round({a.x - 5, a.y - 4, a.w + 10, 104}, 11, hex(0x2A3148));
            little_home(g, a, 0);
            g.round(b, 5, th.panel);
            for (int i = 0; i < 3; i++) { g.round({b.x + 5, b.y + 4 + i * 9, 12, 6}, 2, hex(0x4F8DFF)); g.round({b.x + 21, b.y + 6 + i * 9, 36 - i * 7, 2}, 1, th.faint); }
            g.text(a.r() + 18, a.y + 8, "Apps", F16, ink());
            g.text(a.r() + 18, a.y + 28, "You can touch this one", F10, ink(8));
            g.text(a.r() + 18, b.y - 2, "The keys", F16, ink());
            g.text(a.r() + 18, b.y + 18, "What they do now", F10, ink(8));
            break;
        }
        case MOVE: {
            const auto v = apps();
            if (s_bits & 2 && !(s_bits & 4)) { window(g, {r.cx() - 70, r.y, 140, 84}, app("editor"), true); break; }
            for (int i = 0; i < 8; i++) {
                const Rect c = {r.cx() - 98 + i % 4 * 50, r.y - 2 + i / 4 * 46, 46, 42};
                if (i == s_sel) g.round_grad(c, 10, 0x7DB2FF, 0x3563E8); else g.round(c, 10, veil(), thin());
                if (i == 6) g.icon_in(c, I_STAR, hex(0xFFD24A), 24);
                else g.round({c.cx() - 8, c.cy() - 8, 16, 16}, 5, veil(), i == s_sel ? 16 : thin() * 2);
            }
            break;
        }
        case MODS: {
            static const struct { const char *n, *a, *b; uint32_t c; } K[] = {{"Opt", "The system", "Split, sound, light", 0x4F9BFF}, {"Alt", "Switching", "Switch and close", 0xFF5FA2}, {"Ctrl", "In the app", "Copy, paste, save", 0x9B7BFF}, {"Fn", "Arrows", "While you're typing", 0xFFB02E}};
            for (int i = 0; i < 4; i++) {
                const Rect c = {r.x + 4 + i % 2 * 150, r.y - 4 + i / 2 * 44, 144, 40};
                const bool on = s_bits >> i & 1;
                g.round(c, 10, veil(), on ? thin() * 2 : thin());
                const Rect k = {c.x + 5, c.y + 5, 36, 30};
                g.round_grad(k, 8, on ? 0x5BE08A : K[i].c, on ? 0x23A55A : (K[i].c >> 1 & 0x7F7F7F) + (K[i].c >> 2 & 0x3F3F3F));
                g.text_in(k, K[i].n, F12B, 0xFFFF, CENTER);
                g.text(c.x + 48, c.y + 4, K[i].a, F12B, ink(), c.w - 52);
                g.text(c.x + 48, c.y + 21, K[i].b, F10, ink(8), c.w - 50);
            }
            g.text_in({r.x, r.y + 84, r.w, 16}, "A tap keeps one ready for the next key; two taps keep it on.", F10, ink(6), CENTER);
            break;
        }
        case OPEN: {
            if (!(s_bits & 1)) { caps(g, r.cx(), r.y + 34, {{"Opt", false}}); break; }
            const float e = ease(s_picks ? s_in : s_at, 260);
            const Rect m = {r.cx() - 120, r.y - 4 + (int)((1 - e) * 30), 240, 96};
            g.round(m, 12, veil(), thin() + 2);
            g.round({m.x + 8, m.y + 7, m.w - 16, 20}, 7, veil(), thin() + 3);
            g.icon(m.x + 14, m.y + 9, I_SEARCH, ink(8));
            g.text_in({m.x + 36, m.y + 7, 180, 20}, s_typed.empty() ? "Now type a letter or two" : s_typed.c_str(), F10, ink(s_typed.empty() ? 10 : 0));
            int n = 0;
            for (auto *a : apps()) {
                if (!s_typed.empty() && strncasecmp(a->name, s_typed.c_str(), s_typed.size())) continue;
                if (n >= 5) break;
                g.tile({m.x + 11 + n * 45, m.y + 35, 36, 36}, a->icon, a->color);
                g.text_in({m.x + 6 + n * 45, m.y + 74, 46, 14}, a->name, F10, ink(), CENTER);
                n++;
            }
            if (!n) g.text_in({m.x, m.y + 40, m.w, 20}, "No app starts with that", F10, ink(6), CENTER);
            break;
        }
        case SWITCH: {
            static const char *const A[] = {"terminal", "files", "gps"};
            for (int i = 0; i < 3; i++) {
                const bool lit = s_alt ? i == s_picks % 3 : ok && i == s_picks % 3;
                const int up = lit ? 5 : 0;
                window(g, {r.x + 13 + i * 97 - up, r.y + 2 - up, 86 + up * 2, 52 + up * 2}, app(A[i]), lit);
            }
            caps(g, r.cx(), r.y + 69, {{"Alt", s_alt || ok}, {"Enter", s_picks > 0}});
            break;
        }
        case CLOSE: {
            const float e = ok ? ease(s_at, 260) : 0;
            if (e < 1) { const int k = (int)(e * 34); window(g, {r.cx() - 62 + k * 62 / 34, r.y - 2 + k, 124 - k * 124 / 34, 64 - k * 64 / 34}, app("groove"), true); }
            else g.text_in({r.x, r.y + 16, r.w, 30}, "Closed", F16, ink(), CENTER);
            caps(g, r.cx(), r.y + 69, {{"Alt", ok}, {"Del", ok}});
            break;
        }
        case HOME: {
            const Rect h = {r.cx() - 62, r.y - 6, 124, 74};
            little_home(g, h, ok ? 5 : 0);
            const float e = ok ? ease(s_at, 300) : 0;
            if (e < 1) { const Rect was = g.clip; g.clip = h; window(g, {h.x + 3, h.y + 3 + (int)(e * 80), h.w - 6, h.h - 6}, app("terminal"), false); g.clip = was; }
            caps(g, r.cx(), r.y + 71, {{"Esc", ok}});
            break;
        }
        case TOUCH: {
            static const struct { Icon i; const char *a, *b; } K[] = {{I_UP, "Swipe up from the bottom edge", "Home"}, {I_RIGHT, "Swipe to the right", "Back"}, {I_DOWN, "Pull down from the top", "Left: all apps. Right: quick settings"}};
            for (int i = 0; i < 3; i++) {
                const Rect c = {r.x + 14, r.y - 6 + i * 35, r.w - 28, 33};
                g.round(c, 10, veil(), s_bits >> i & 1 ? thin() * 2 : thin());
                g.tile({c.x + 5, c.y + 4, 26, 26}, K[i].i, 0x4F9BFF);
                g.text(c.x + 40, c.y + 3, K[i].a, F12, ink(), c.w - 66);
                g.text(c.x + 40, c.y + 18, K[i].b, F10, ink(8), c.w - 66);
                tick_at(g, c.r() - 23, c.y + 9, s_bits >> i & 1);
            }
            break;
        }
        case POWER: {
            const Rect d = {r.cx() - 110, r.y - 8, 76, 84};
            g.round(d, 10, hex(0x2A3148));
            g.round({d.x + 7, d.y + 6, d.w - 14, 38}, 4, th.panel);
            for (int i = 0; i < 18; i++) g.round({d.x + 8 + i % 6 * 10, d.y + 50 + i / 6 * 10, 8, 8}, 2, hex(0x4A5472));
            g.round_grad({d.r() + 1, d.y + 8, 7, 20}, 3, 0xFFC45E, 0xFF8A3C);
            g.line((float)d.r() + 12, (float)d.y + 18, (float)d.r() + 30, (float)d.y + 18, 2, ink());
            g.text(d.r() + 36, d.y + 9, "G0", F16, ink());
            g.text(d.r() + 36, d.y + 34, "Hold: restart, power off", F10, ink(4));
            g.text(d.r() + 36, d.y + 49, "Press when off: on", F10, ink(4));
            break;
        }
        case END: {
            static const struct { const char *k, *t; uint32_t c; } K[] = {{"Alt + Enter", "Switch apps", 0xFF5FA2}, {"Alt + Del", "Close", 0xFF6B5E}, {"Esc", "Home", 0x4F9BFF}, {"Tap Opt", "All apps", 0x3CCB5A}, {"Hold a key", "See what it does", 0x9B7BFF}};
            for (int i = 0; i < 5; i++) {
                const Rect c = {r.x + 26, r.y - 26 + i * 24, r.w - 52, 22};
                g.round(c, 8, veil(), thin());
                g.round_grad({c.x + 2, c.y + 2, 96, 18}, 6, K[i].c, (K[i].c >> 1 & 0x7F7F7F) + (K[i].c >> 2 & 0x3F3F3F));
                g.text_in({c.x + 2, c.y + 2, 96, 18}, K[i].k, F12B, 0xFFFF, CENTER);
                g.text_in({c.x + 112, c.y, c.w - 118, c.h}, K[i].t, F12, ink());
            }
            break;
        }
        default: break;
    }
}
}  // namespace

void begin() { s_done = NO; go(0); }
Done done() { return s_done; }
bool shows_mods() { return s_step == MODS; }
bool wants_g0() { return s_step == POWER; }

bool key(const Key &k, const Keyboard &kb)
{
    const uint16_t c = k.nav && !(k.mods & (M_OPT | M_ALT | M_CTRL)) ? k.nav : k.code;
    if (k.repeat && s_step != MOVE) return false;
    switch (s_step) {
        case MOVE:
            if (s_bits & 2 && !(s_bits & 4)) { if (c == K_BKSP) did(4); return true; }
            if (c == K_LEFT && s_sel % 4 > 0) s_sel--, did(1);
            else if (c == K_RIGHT && s_sel % 4 < 3) s_sel++, did(1);
            else if (c == K_UP && s_sel > 3) s_sel -= 4, did(1);
            else if (c == K_DOWN && s_sel < 4) s_sel += 4, did(1);
            else if (c == K_ENTER && s_sel == 6 && !complete()) { did(3); return true; }
            else if (c == K_ENTER && !complete()) return false;
            else break;
            return true;
        case OPEN:
            if (c == K_OPT_TAP) { did(1); return true; }
            if (s_bits & 1) {
                if (k.ch && isalpha((uint8_t)k.ch) && s_typed.size() < 10) { if (!s_picks++) s_in = s_at; s_typed += k.ch; did(2); return true; }
                if (c == K_BKSP && !s_typed.empty()) { s_typed.pop_back(); return true; }
            }
            break;
        case SWITCH:
            if (k.mods == M_ALT && c == K_ENTER) {
                if (complete()) s_bits = 0;   // once more
                s_picks++, s_alt = true;
                if (!(kb.held() & M_ALT)) s_alt = false, did(1);   // Alt was tapped first
                return true;
            }
            break;
        case CLOSE: if (k.mods == M_ALT && c == K_BKSP) { did(1); return true; } break;
        case HOME: if (c == K_ESC) { did(1); return true; } break;
        default: break;
    }
    if (k.mods & kb.held()) return false;   // (one that was tapped and still waits doesn't matter)
    if (c == K_ENTER) go(s_step + 1);
    else if (c == K_BKSP) { if (s_step) go(s_step - 1); }
    else if (c == K_ESC) s_done = YES;   // not now
    else return false;
    return true;
}

bool held(uint8_t m)
{
    if (s_step == MODS) for (int i = 0; i < 4; i++) { static const uint8_t M[] = {M_OPT, M_ALT, M_CTRL, M_FN}; if (m & M[i]) did(1u << i); }
    if (s_step == SWITCH && s_alt && !(m & M_ALT)) s_alt = false, did(1);
    return true;
}

void view(Ui &ui)
{
    Gfx &g = ui.g;
    const bool ok = complete(), last = s_step == END, need = NEED[s_step];
    // ---- a finger
    if (s_step == TOUCH && !ui.drawing) {
        const Event e = ui.ev;
        if (e.t == Event::DOWN) s_dx = e.x, s_dy = e.y;
        if (e.t == Event::UP) { if (s_dy > SH - 36 && e.y < s_dy - 36) did(1); else if (s_dy < 40 && e.y > s_dy + 24) did(4); }
        if (e.t == Event::KEY && e.key.code == K_ESC) { did(2); ui.ev.t = Event::NONE; }   // the toolkit's word for a swipe to the right
    }
    if (ui.key(K_ESC) && s_step) { go(s_step - 1); return; }
    const Rect left = {10, SH - 40, 104, 32}, right = {SW - 124, SH - 40, 114, 32}, x = {SW - 40, 6, 34, 30};
    const bool wifi = last && !net::wifi_status().connected;
    const auto hl = ui.hit(ui.id("left"), left, false), hr = ui.hit(ui.id("right"), right, false), hx = ui.hit(ui.id("x"), x, false);
    if (hr.click) { go(s_step + 1); return; }
    if (hl.click) { if (wifi) s_done = WIFI; else if (!s_step) s_done = YES; else go(s_step - 1); return; }
    if (hx.click) { s_done = YES; return; }
    if (!ui.drawing) return;

    // ---- the page
    g.blit(0, 0, wall::soft(), SW, SH, SW);
    const int n = STEPS, bw = (SW - 72) / n;
    for (int i = 0; i < n; i++) g.round({16 + i * bw, 14, bw - 4, 4}, 2, i <= s_step ? hex(th.dark ? 0x6FA8FF : 0x3563E8) : veil(), i <= s_step ? 32 : thin() * 2);
    g.icon_in(x, I_CLOSE, ink(hx.down ? 0 : 10));
    g.text(16, 27, T[s_step].title, F20, ink());
    g.wrap({16, 54, SW - 32, 60}, T[s_step].text, F12, ink(4));
    picture(g, {10, last ? 102 : 96, SW - 20, 104});
    auto button = [&](Rect r, const char *t, bool strong, bool down) {
        if (strong) g.round_grad(r, 10, down ? 0x4A7BFF : 0x6FA8FF, down ? 0x2A4FC8 : 0x3563E8); else g.round(r, 10, veil(), down ? thin() * 3 : thin());
        g.text_in(r, t, F12B, strong ? (Color)0xFFFF : ink(4), CENTER);
    };
    button(left, wifi ? "Join Wi-Fi" : s_step ? "Back" : "Skip it", false, hl.down);
    button(right, last ? "Start" : !need || ok ? "Next" : "Skip this", !need || ok, hr.down);
    if (need && ok) { const float e = ease(s_at, 240); const int k = (int)(8 * e); g.circle((float)SW / 2 - 8, SH - 24, (float)k + 3, hex(0x2FB566)); if (e >= 1) g.icon(SW / 2 - 16, SH - 32, I_CHECK, 0xFFFF); }
    if (os::millis() - s_in < 1000 || os::millis() - s_at < 320) ui.anim = true;
}

// ---------------------------------------------------------------- Core 1
void keyboard(Gfx &g, Rect r, const std::vector<int> &lit, uint64_t down, bool names)
{
    const int kw = r.w / 14, kh = r.h / 4, x0 = r.x + (r.w - kw * 14) / 2;
    auto cell = [&](int raw) { return Rect{x0 + raw % 14 * kw, r.y + raw / 14 * kh, kw, kh}.in(1); };
    auto is = [&](int raw) { return std::find(lit.begin(), lit.end(), raw) != lit.end(); };
    for (int raw = 0; raw < 56; raw++) {
        if (is(raw)) continue;
        const Rect c = cell(raw);
        const bool dn = down >> raw & 1;
        g.round(c, 3, dn ? th.press : th.card, dn ? 32 : 20);
        const std::string l = key_label(raw);
        if (names && l.size() == 1) g.text_in(c, l, F10, th.faint, CENTER);
    }
    for (int raw : lit) {   // over their neighbours, big enough to read
        if (raw >= 56) continue;
        const char *l = key_label(raw);
        const Rect c = cell(raw);
        const int w = std::max(c.w + 2, text_w(l, F12B) + 10);
        Rect k = {c.cx() - w / 2, c.y - 2, w, c.h + 4};
        k.x = std::max(r.x, std::min(r.r() - w, k.x));
        const bool dn = down >> raw & 1;
        g.round(k.in(-1), 5, th.bg);
        g.round_grad(k, 5, dn ? 0x5BE08A : 0x7DB2FF, dn ? 0x23A55A : 0x3563E8);
        g.text_in(k, l, F12B, 0xFFFF, CENTER);
    }
}

void lower(Gfx &g, uint64_t down)
{
    std::vector<int> lit;
    std::string say;
    const bool ok = complete() && NEED[s_step];
    const int up = 39, lf = 52, dn = 53, rt = 54;
    switch (s_step) {
        case WELCOME: lit = {RAW_ENTER, RAW_ESC}; say = "Enter goes on, Esc skips this"; break;
        case SCREENS: say = "This is the lower one. Enter goes on"; break;
        case MOVE:
            if (s_bits & 2 && !ok) lit = {RAW_DEL}, say = "Del goes back";
            else if (s_sel == 6) lit = {RAW_ENTER}, say = "Enter opens it";
            else lit = {up, lf, dn, rt}, say = "Go to the star";
            break;
        case MODS: { static const int K[] = {RAW_OPT, RAW_ALT, RAW_CTRL, RAW_FN}; for (int i = 0; i < 4; i++) if (!(s_bits >> i & 1)) lit.push_back(K[i]); say = "Hold one of them"; break; }
        case OPEN: if (!(s_bits & 1)) lit = {RAW_OPT}, say = "Tap Opt and let go"; else say = "Type a letter: G, or F"; break;
        case SWITCH: lit = {RAW_ALT, RAW_ENTER}; say = s_alt ? "Enter again, or let go of Alt" : "Hold Alt, press Enter"; break;
        case CLOSE: lit = {RAW_ALT, RAW_DEL}; say = "Hold Alt, press Del"; break;
        case HOME: lit = {RAW_ESC}; say = "Press Esc"; break;
        case TOUCH: say = "Swipe on the screen above"; break;
        case POWER: say = "G0 is on the side, not up here"; break;
        case END: say = "Enter: start"; break;
        default: break;
    }
    if (ok) lit = {RAW_ENTER}, say = s_step == OPEN ? "That's how. Enter goes on" : "Well done. Enter goes on";
    if (lit.empty() && s_step != OPEN && s_step != TOUCH) lit = {RAW_ENTER};
    if (s_step == POWER) lit = {RAW_ENTER}, say = "G0 is on the side. Enter goes on";
    g.fill(th.bg);
    keyboard(g, {2, 8, LW - 4, 92}, lit, down);
    g.text_in({4, 107, LW - 8, 24}, say, F12B, ok ? th.good : th.text, CENTER);
}
}  // namespace tour
