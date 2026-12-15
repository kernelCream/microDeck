// MicroAI: both screens' drawing (portable: the PC preview draws them too).
//   CYD (320 x 240)        the conversation, formatted: answers in good type, code in blocks
//   Cardputer (240 x 135)  the end of the conversation, the prompt being written, settings
// Grey on black; colour only for what is picked and for trouble.
#pragma once
#include "gfx.h"
#include "theme.h"
#include "ai_font.h"
#include "ai_md.h"
#include "ai_link.h"
#include <stdio.h>
#include <time.h>
#include <math.h>

namespace aview {

constexpr uint16_t ACC = th::c565(255, 255, 255);   // what is picked: white on grey
constexpr uint16_t SEL_BG = th::c565(44, 44, 48);

enum Align { LEFT, RIGHT, CENTER };
inline void text(Gfx &g, int x, int y, const char *s, int n, int font, uint16_t c, Align a = LEFT)
{
    int h = afont::height(font);
    if (!g.rows(y - 2, h + 4) || n <= 0) return;
    char buf[200];
    if (n > 199) n = 199;
    memcpy(buf, s, n);
    buf[n] = 0;
    g.s->setFont(afont::get(font));
    g.s->setTextColor(c);
    g.s->setTextDatum(a == LEFT ? lgfx::top_left : a == RIGHT ? lgfx::top_right : lgfx::top_center);
    g.s->drawString(buf, x, y - g.oy);
}
inline void text(Gfx &g, int x, int y, const char *s, int font, uint16_t c, Align a = LEFT) { text(g, x, y, s, (int)strlen(s), font, c, a); }

// as much of s as fits in w, with an ellipsis when cut
inline void fit(char *out, int on, const char *s, int font, int w)
{
    int n = (int)strlen(s);
    if (afont::width(font, s, n) <= w) { snprintf(out, on, "%s", s); return; }
    int ell = afont::advance(font, 0x2026), k = 0, x = 0;
    while (k < n) {
        int len;
        int a = afont::advance(font, afont::utf8(s + k, n - k, &len));
        if (x + a + ell > w) break;
        x += a;
        k += len;
    }
    while (k > 0 && s[k - 1] == ' ') k--;
    snprintf(out, on, "%.*s\xE2\x80\xA6", k, s);
}

inline void fmt_hm(uint32_t t, char *o, int n)
{
    time_t tt = t;
    struct tm tm;
    gmtime_r(&tt, &tm);
    snprintf(o, n, "%02d:%02d", tm.tm_hour, tm.tm_min);
}

inline void battery(Gfx &g, int x, int y, int pct, bool charging)   // x, y: top left, 18 x 9
{
    uint16_t edge = th::FAINT, c = charging ? th::GOOD : pct <= 15 ? th::BAD : th::DIM;
    g.sround(x, y, 16, 9, 3, edge);
    g.sround(x + 1, y + 1, 14, 7, 2, th::BG);
    g.fill(x + 17, y + 3, 1, 3, edge);
    if (pct > 0) g.fill(x + 2, y + 2, 3 + 9 * (pct > 100 ? 100 : pct) / 100, 5, c);
}

// three dots that breathe, after a word ("Thinking")
inline void dots(Gfx &g, int x, int y, int font, float t, uint16_t c)
{
    for (int i = 0; i < 3; i++) {
        float k = 0.35f + 0.65f * (0.5f + 0.5f * sinf(t * 6.0f - i * 0.9f));
        int cy = y + afont::face(font).ascent - 2;
        g.circle(x + 3 + i * 7, cy, 2, th::mix(th::BG, c, k));
    }
}

inline const char *phase_word(uint8_t p)
{
    switch (p) {
        case AP_OFFLINE: return "Offline";
        case AP_JOINING: return "Joining Wi-Fi";
        case AP_READY: return "Ready";
        case AP_SENDING: return "Sending";
        case AP_THINKING: return "Thinking";
        case AP_WRITING: return "Writing";
        default: return "Error";
    }
}
inline bool busy(uint8_t p) { return p == AP_SENDING || p == AP_THINKING || p == AP_WRITING; }

// the visible lines of a layout, scrolled by `scroll`, into rows [top, top + h) at x0
inline void lines(Gfx &g, const amd::Style &s, const amd::Msg *m, int nm, const amd::Layout &lay, int x0, int top, int h, int scroll,
                  const char *model, uint8_t phase, float t, int dots_font)
{
    if (!g.rows(top, h)) return;
    // the first line on show
    int lo = 0, hi = lay.n;
    while (lo < hi) {
        int mid = (lo + hi) / 2;
        if (lay.lines[mid].y + lay.lines[mid].h + 6 < scroll) lo = mid + 1;
        else hi = mid;
    }
    for (int i = lo; i < lay.n; i++) {
        const amd::Line &l = lay.lines[i];
        int y = top + l.y - scroll;
        if (y > top + h + 6) break;
        if (l.kind == amd::K_EMPTY) {
            if (l.msg == nm - 1 && (phase == AP_SENDING || phase == AP_THINKING)) {
                int w = afont::width(dots_font, "Thinking", 8);
                text(g, x0, y, "Thinking", dots_font, th::DIM);
                dots(g, x0 + w + 2, y, dots_font, t, th::DIM);
            }
            continue;
        }
        amd::draw_line(g, s, m, l, x0, y, model);
    }
}

// ================================================================ the CYD
namespace cyd {
constexpr int W = 320, H = 240, MX = 12, TOP = 30, BOTTOM = 4;

inline amd::Style style()
{
    amd::Style s;
    s.width = W - 2 * MX - 4;
    s.body = afont::BODY, s.bold = afont::BODY_B, s.ital = afont::BODY_I, s.mono = afont::MONO;
    s.h1 = afont::H1, s.h2 = afont::H2, s.h3 = afont::BODY_B, s.label = afont::SMALL_B;
    s.lead = 2, s.para = 8, s.msg_gap = 16, s.indent = 16, s.code_pad = 7;
    return s;
}
inline int view_h() { return H - TOP - BOTTOM; }

struct View {
    const amd::Msg *m = nullptr;
    int nm = 0;
    const amd::Layout *lay = nullptr;
    float scroll = 0;
    AState st = {};
    bool linked = false;
    float t = 0;          // seconds, for the animations
    bool follow = true;   // at the end, following the answer
    int pressed = -1;     // the button under a finger (B_)
};
inline int max_scroll(const View &v) { int m = (v.lay ? v.lay->height : 0) - view_h(); return m > 0 ? m : 0; }

// What can be tapped: New and Again in the header (Stop while an answer comes), and a round button that
// goes back to the end when the conversation has been scrolled up. Laid out once, for drawing and touch.
enum { B_NEW, B_AGAIN, B_STOP, B_END, B_COUNT };
struct Box { int x, y, w, h; };
inline bool box(const View &v, int b, Box *o)
{
    bool live = busy(v.st.phase);
    switch (b) {
        case B_STOP: if (!live) return false; *o = {W - 64, 0, 64, TOP}; return true;
        case B_NEW: if (live || !v.nm) return false; *o = {W - 56, 0, 56, TOP}; return true;
        case B_AGAIN: if (live || !v.nm) return false; *o = {W - 120, 0, 64, TOP}; return true;
        case B_END: if (v.follow || max_scroll(v) <= 0) return false; *o = {W - 52, H - 52, 44, 44}; return true;
    }
    return false;
}
inline int hit(const View &v, int x, int y)
{
    for (int b = 0; b < B_COUNT; b++) {
        Box o;
        if (box(v, b, &o) && x >= o.x && x < o.x + o.w && y >= o.y && y < o.y + o.h) return b;
    }
    return -1;
}

inline void header(Gfx &g, const View &v)
{
    char b[48];
    text(g, MX, 7, "MicroAI", afont::SMALL_B, th::DIM);
    int x = MX + afont::width(afont::SMALL_B, "MicroAI", 7) + 8;
    fit(b, sizeof b, v.st.model, afont::SMALL, 96);
    text(g, x, 7, b, afont::SMALL, th::FAINT);
    // right: the buttons, then what is happening and the clock
    int rx = W - MX;
    static const char *const NAMES[B_COUNT] = {"New", "Again", "Stop", ""};
    for (int k = B_NEW; k <= B_STOP; k++) {
        Box o;
        if (!box(v, k, &o)) continue;
        text(g, o.x + o.w / 2, 7, NAMES[k], afont::SMALL_B, v.pressed == k ? th::TEXT : th::DIM, CENTER);
        if (o.x - 8 < rx) rx = o.x - 8;
    }
    if (v.st.now) {
        fmt_hm(v.st.now, b, sizeof b);
        text(g, rx, 7, b, afont::SMALL_B, th::DIM, RIGHT);
        rx -= afont::width(afont::SMALL_B, b, (int)strlen(b)) + 10;
    }
    const char *w = !v.linked ? "Cardputer?" : v.st.phase == AP_ERROR ? "Error" : phase_word(v.st.phase);
    uint16_t c = v.st.phase == AP_ERROR || !v.linked ? th::BAD : v.st.phase == AP_OFFLINE ? th::WARN : th::FAINT;
    if (!busy(v.st.phase) || v.nm == 0) text(g, rx, 7, w, afont::SMALL, c, RIGHT);   // (busy: Stop says it)
    g.fill(0, TOP - 4, W, 1, th::c565(30, 30, 33));
}

// back to the end: a round button with a chevron, over the conversation
inline void end_button(Gfx &g, const View &v)
{
    Box o;
    if (!box(v, B_END, &o)) return;
    int cx = o.x + o.w / 2, cy = o.y + o.h / 2;
    g.scircle(cx, cy, 18, v.pressed == B_END ? th::c565(80, 80, 86) : th::c565(52, 52, 56));
    g.wline(cx - 7, cy - 3, cx, cy + 4, 2.4f, th::TEXT);
    g.wline(cx, cy + 4, cx + 7, cy - 3, 2.4f, th::TEXT);
}

inline void draw(Gfx &g, const View &v)
{
    g.fill(0, 0, W, H, th::BG);
    amd::Style s = style();
    int scroll = (int)lroundf(v.scroll);
    if (v.nm == 0) {   // nothing yet
        text(g, W / 2, 86, "Ask anything", afont::H1, th::TEXT, CENTER);
        const char *hint = v.st.phase == AP_OFFLINE ? v.st.status : "Type on the Cardputer, Enter sends";
        text(g, W / 2, 120, hint, afont::SMALL, v.st.phase == AP_OFFLINE ? th::WARN : th::DIM, CENTER);
        if (v.st.phase != AP_OFFLINE) text(g, W / 2, 140, "Tab: settings    Ctrl N: new chat", afont::SMALL, th::FAINT, CENTER);
    } else if (v.lay) {
        lines(g, s, v.m, v.nm, *v.lay, MX, TOP, view_h(), scroll, v.st.model, v.st.phase, v.t, afont::BODY);
        // the scroll bar, thin, when there is more than a screen
        int ms = max_scroll(v);
        if (ms > 0) {
            int vh = view_h(), bh = vh * vh / (v.lay->height > 1 ? v.lay->height : 1);
            if (bh < 16) bh = 16;
            int by = TOP + (vh - bh) * scroll / ms;
            g.fill(W - 4, by, 2, bh, th::c565(70, 70, 74));
        }
    }
    // a line of trouble at the foot (an error stays in the conversation too)
    g.fill(0, 0, W, TOP - 4, th::BG);   // the conversation slides under the header
    header(g, v);
    end_button(g, v);
}
}  // namespace cyd

// ================================================================ the Cardputer
namespace cp {
constexpr int W = 240, H = 135, MX = 6, HEAD = 17, LINE_H = 15;

inline amd::Style style()
{
    amd::Style s;
    s.width = W - 2 * MX;
    s.body = afont::SMALL, s.bold = afont::SMALL_B, s.ital = afont::SMALL_I, s.mono = afont::MONO_S;
    s.h1 = afont::HEAD_S, s.h2 = afont::HEAD_S, s.h3 = afont::SMALL_B, s.label = afont::SMALL_B;
    s.lead = 1, s.para = 4, s.msg_gap = 7, s.indent = 10, s.code_pad = 3;
    return s;
}

inline void header(Gfx &g, const char *model, uint8_t phase, uint32_t now, int battery_pct, bool charging, bool wifi)
{
    char b[40];
    text(g, MX, 2, "MicroAI", afont::SMALL_B, th::DIM);
    int x = MX + afont::width(afont::SMALL_B, "MicroAI", 7) + 6;
    fit(b, sizeof b, model, afont::SMALL, 92);
    text(g, x, 2, b, afont::SMALL, th::FAINT);
    int rx = W - MX;
    if (battery_pct >= 0) { battery(g, rx - 18, 5, battery_pct, charging); rx -= 24; }
    if (now) {
        fmt_hm(now, b, sizeof b);
        text(g, rx, 2, b, afont::SMALL_B, th::DIM, RIGHT);
        rx -= afont::width(afont::SMALL_B, b, (int)strlen(b)) + 6;
    }
    if (!wifi) text(g, rx, 2, "no Wi-Fi", afont::SMALL, th::WARN, RIGHT);
    (void)phase;
    g.fill(0, HEAD - 1, W, 1, th::c565(30, 30, 33));
}

// the prompt box's lines: where each starts (wrapped at the box's width)
inline int input_lines(const char *t, int n, int w, int *starts, int max)
{
    int k = 0, a = 0;
    starts[k++] = 0;
    int x = 0, brk = -1;
    for (int i = 0; i < n && k < max;) {
        int len;
        uint32_t cp = afont::utf8(t + i, n - i, &len);
        if (cp == '\n') { starts[k++] = i + 1; x = 0; brk = -1; a = i + 1; i += len; continue; }
        int cw = afont::advance(afont::SMALL, cp);
        if (cp == ' ') brk = i + 1;
        if (x + cw > w && x > 0) {
            int s = brk > a ? brk : i;
            starts[k++] = s;
            a = s;
            x = afont::width(afont::SMALL, t + s, i - s);
            brk = -1;
        }
        x += cw;
        i += len;
    }
    return k;
}

struct Chat {
    const amd::Msg *m = nullptr;
    int nm = 0;
    const amd::Layout *lay = nullptr;
    int scroll = 0;
    const char *input = "";
    int input_n = 0, cursor = 0;
    bool cursor_on = true;
    uint8_t phase = AP_READY;
    const char *status = "";
    const char *model = "";
    uint32_t now = 0;
    int battery = -1;
    bool charging = false, wifi = false;
    float t = 0;
};

// how tall the prompt box is for this text (1 to 3 lines)
inline int input_h(const Chat &c)
{
    int st[64];
    int k = input_lines(c.input, c.input_n, W - 2 * MX - 4, st, 64);
    if (k > 3) k = 3;
    return k * LINE_H + 7;
}
inline int chat_view_h(const Chat &c) { return H - HEAD - input_h(c) - 1; }

inline void draw_chat(Gfx &g, const Chat &c)
{
    g.fill(0, 0, W, H, th::BG);
    amd::Style s = style();
    int ih = input_h(c), vh = H - HEAD - ih - 1;
    if (c.nm == 0) {
        text(g, W / 2, HEAD + 16, "Ask anything", afont::HEAD_S, th::TEXT, CENTER);
        const char *l1 = c.phase == AP_OFFLINE || c.phase == AP_ERROR ? c.status : "Enter sends.  Fn ; . scroll";
        text(g, W / 2, HEAD + 38, l1, afont::SMALL, c.phase == AP_OFFLINE ? th::WARN : th::DIM, CENTER);
        text(g, W / 2, HEAD + 54, "Tab settings   Ctrl N new chat", afont::SMALL, th::FAINT, CENTER);
    } else if (c.lay) {
        lines(g, s, c.m, c.nm, *c.lay, MX, HEAD + 3, vh - 3, c.scroll, c.model, c.phase, c.t, afont::SMALL);
    }
    // the prompt
    int y0 = H - ih;
    g.fill(0, y0 - 1, W, ih + 1, th::BG);
    g.fill(0, y0 - 1, W, 1, th::c565(36, 36, 40));
    if (busy(c.phase)) {
        const char *w = phase_word(c.phase);
        text(g, MX, y0 + 4, w, afont::SMALL, th::DIM);
        dots(g, MX + afont::width(afont::SMALL, w, (int)strlen(w)) + 2, y0 + 4, afont::SMALL, c.t, th::DIM);
        text(g, W - MX, y0 + 4, "` stops", afont::SMALL, th::FAINT, RIGHT);
    } else {
        int st[64];
        int k = input_lines(c.input, c.input_n, W - 2 * MX - 4, st, 64);
        // the cursor's line, and the three lines around it that show
        int cl = 0;
        for (int i = 0; i < k; i++) if (st[i] <= c.cursor) cl = i;
        int first = cl >= 3 ? cl - 2 : 0;
        if (c.input_n == 0) text(g, MX + 2, y0 + 4, c.phase == AP_OFFLINE ? "No Wi-Fi" : "Ask anything", afont::SMALL, th::FAINT);
        for (int i = first; i < k && i < first + 3; i++) {
            int a = st[i], b = i + 1 < k ? st[i + 1] : c.input_n;
            int e = b;
            if (e > a && c.input[e - 1] == '\n') e--;
            int y = y0 + 4 + (i - first) * LINE_H;
            text(g, MX + 2, y, c.input + a, e - a, afont::SMALL, th::TEXT);
            if (i == cl && c.cursor_on) {
                int cx = MX + 2 + afont::width(afont::SMALL, c.input + a, c.cursor - a);
                g.fill(cx, y + 1, 1, LINE_H - 2, ACC);
            }
        }
    }
    g.fill(0, 0, W, HEAD, th::BG);   // the conversation slides under the header
    header(g, c.model, c.phase, c.now, c.battery, c.charging, c.wifi);
}

// a list of settings: label on the left, value on the right; the picked row lit
struct Row { const char *label; char value[48]; bool action; };
inline void draw_list(Gfx &g, const char *title, const Row *rows, int n, int sel, int top, const char *foot)
{
    g.fill(0, 0, W, H, th::BG);
    text(g, MX, 2, title, afont::SMALL_B, th::TEXT);
    g.fill(0, HEAD - 1, W, 1, th::c565(30, 30, 33));
    const int RH = 18, ROWS = 5;
    for (int i = 0; i < ROWS && top + i < n; i++) {
        int k = top + i, y = HEAD + 2 + i * RH;
        bool on = k == sel;
        if (on) g.sround(2, y, W - 4, RH - 1, 4, SEL_BG);
        text(g, MX + 2, y + 2, rows[k].label, afont::SMALL, on ? th::TEXT : th::DIM);
        char v[48];
        fit(v, sizeof v, rows[k].value, afont::SMALL, 130);
        text(g, W - MX - 2, y + 2, v, afont::SMALL, on ? ACC : th::FAINT, RIGHT);
    }
    if (n > ROWS) {
        int bh = (ROWS * RH) * ROWS / n, by = HEAD + 2 + (ROWS * RH - bh) * top / (n - ROWS);
        g.fill(W - 2, by, 2, bh, th::c565(70, 70, 74));
    }
    g.fill(0, H - 17, W, 1, th::c565(30, 30, 33));
    text(g, MX, H - 15, foot, afont::SMALL, th::FAINT);
}

// one line of text being entered (an API key shows only its last four characters)
inline void draw_entry(Gfx &g, const char *title, const char *hint, const char *val, int n, bool secret, bool cursor_on)
{
    g.fill(0, 0, W, H, th::BG);
    text(g, MX, 2, title, afont::SMALL_B, th::TEXT);
    g.fill(0, HEAD - 1, W, 1, th::c565(30, 30, 33));
    char shown[200];
    int k = 0;
    if (secret && n > 4) {
        int dots = n - 4 > 20 ? 20 : n - 4;
        for (int i = 0; i < dots && k < 190; i++) shown[k++] = '*';
        memcpy(shown + k, val + n - 4, 4);
        k += 4;
    } else {
        k = n < 199 ? n : 199;
        memcpy(shown, val, k);
    }
    shown[k] = 0;
    // the end of what was typed, if it's long
    int w = W - 2 * MX - 8, start = 0;
    while (start < k && afont::width(afont::SMALL, shown + start, k - start) > w) start++;
    g.sround(MX - 2, 34, W - 2 * MX + 4, 22, 5, th::c565(28, 28, 31));
    text(g, MX + 3, 38, shown + start, k - start, afont::SMALL, th::TEXT);
    if (cursor_on) g.fill(MX + 3 + afont::width(afont::SMALL, shown + start, k - start) + 1, 38, 1, 14, ACC);
    if (secret && n) {
        char b[24];
        snprintf(b, sizeof b, "%d characters", n);
        text(g, W - MX, 60, b, afont::SMALL, th::FAINT, RIGHT);
    }
    // the hint, wrapped
    int y = 78, a = 0, hn = (int)strlen(hint);
    while (a < hn && y < H - 18) {
        int b = a, last = -1, x = 0;
        while (b < hn && hint[b] != '\n') {
            int cw = afont::advance(afont::SMALL, (uint8_t)hint[b]);
            if (x + cw > W - 2 * MX) break;
            if (hint[b] == ' ') last = b;
            x += cw;
            b++;
        }
        if (b < hn && hint[b] != '\n' && last > a) b = last;
        text(g, MX, y, hint + a, b - a, afont::SMALL, th::DIM);
        y += 15;
        a = b + 1;
    }
    g.fill(0, H - 17, W, 1, th::c565(30, 30, 33));
    text(g, MX, H - 15, "Enter: keep    `: cancel    Del: erase", afont::SMALL, th::FAINT);
}
}  // namespace cp

}  // namespace aview
