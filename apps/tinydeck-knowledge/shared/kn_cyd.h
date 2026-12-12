// MicroKnowledge, the CYD's side (portable: the CYD runs it, and the PC simulation too).
//   KV_HOME  the dashboard: the five apps, what is due, where you were
//   KV_DOC   a document: an article, a page, a lesson, a note as you write it, a list's preview
//   KV_CARD  a flash card, large and centred
// It keeps one document, lays it out when it has all of it, scrolls it (keys from the Cardputer, a
// finger here), picks links and sends back the one followed, and says what part is on show.
#pragma once
#include "kn_link.h"
#include "kn_md.h"
#include "kn_ui.h"
#include <vector>

namespace kcyd {

constexpr int W = 320, H = 240, MX = 12, TOP = 30, BOTTOM = 4;
static const char *const APP_NAMES[KA_COUNT] = {"MicroKnowledge", "Encyclopedia", "Notes", "Learn", "Reference", "Flashcards"};

inline kmd::Style doc_style()
{
    kmd::Style s;
    s.width = W - 2 * MX - 4;
    s.body = afont::BODY, s.bold = afont::BODY_B, s.ital = afont::BODY_I, s.mono = afont::MONO;
    s.h1 = afont::H1, s.h2 = afont::H2, s.h3 = afont::BODY_B;
    s.lead = 2, s.para = 8, s.indent = 16, s.code_pad = 7, s.center = false;
    return s;
}
inline kmd::Style card_style()
{
    kmd::Style s = doc_style();
    s.width = W - 2 * 22;
    s.body = afont::H2, s.bold = afont::H2, s.h3 = afont::H2;
    s.lead = 4, s.para = 12;
    s.center = true;
    return s;
}
inline int view_h() { return H - TOP - BOTTOM; }

struct Cyd {
    void (*send)(uint8_t type, const void *p, int n) = nullptr;
    // the document
    char *buf = nullptr;
    int cap = 0, len = 0, total = 0;
    uint16_t rev = 0xFFFF;
    bool complete = false, laid = false;
    uint8_t view = KV_HOME, doc_view = KV_DOC;
    uint32_t anchor = 0;
    int cursor = -1;                 // a note's cursor to keep in view, once laid out
    kmd::Layout lay;
    // the rest
    KState st = {};
    KHome home = {};
    bool have_state = false;
    float scroll = 0, scroll_to = 0;
    bool dragging = false;
    int pick = -1;                   // the picked link (where it starts), -1 none
    bool dirty = true;
    uint32_t now = 0, heard = 0, req_at = 0, data_at = 0;
    // what was said about the part on show
    uint32_t pos_off = 0xFFFFFFFF, pos_at = 0;
    uint8_t pos_pct = 255, pos_flags = 255;
    uint16_t pos_rev = 0;
    // touch
    bool down = false, moved = false;
    int sx = 0, sy = 0, ly = 0;
    uint32_t t0 = 0;

    void begin(char *b, int c, kmd::Line *lines, int nlines, void (*s)(uint8_t, const void *, int))
    {
        buf = b, cap = c, lay.lines = lines, lay.max = nlines, send = s;
        st.view = KV_HOME;
        if (send) send(KL_REQ, nullptr, 0);
    }

    kmd::Style style() const { return doc_view == KV_CARD ? card_style() : doc_style(); }
    int max_scroll() const
    {
        if (!laid) return 0;
        int m = lay.height + 8 - view_h();
        return m > 0 ? m : 0;
    }
    // a document shorter than the screen: a card sits in the middle
    int card_offset() const
    {
        if (doc_view != KV_CARD || !laid) return 0;
        int free_h = view_h() - 10 - lay.height;
        return free_h > 0 ? free_h / 2 : 0;
    }
    bool ready() const { return view == KV_HOME || complete; }

    void ask_again()
    {
        if (now - req_at > 300 || !req_at) { req_at = now | 1; if (send) send(KL_REQ, nullptr, 0); }
    }

    void clamp()
    {
        float ms = (float)max_scroll();
        if (scroll_to > ms) scroll_to = ms;
        if (scroll_to < 0) scroll_to = 0;
    }

    void relayout()
    {
        if (!complete || laid) return;
        lay.build(buf, len, style());
        laid = true;
        float ms = (float)max_scroll();
        if (anchor) {
            int i = lay.line_of(anchor);
            scroll = scroll_to = i < lay.n ? (float)(lay.lines[i].y > 4 ? lay.lines[i].y - 4 : 0) : 0;
            anchor = 0;
        }
        if (scroll_to > ms) scroll = scroll_to = ms;
        if (cursor >= 0) { follow_cursor((uint32_t)cursor, true); cursor = -1; }
        dirty = true;
    }

    void follow_cursor(uint32_t off, bool jump)
    {
        int i = lay.line_of(off);
        if (i >= lay.n) return;
        const kmd::Line &l = lay.lines[i];
        int vh = view_h();
        if (l.y < scroll_to + 16 || l.y + l.h > scroll_to + vh - 24) {
            scroll_to = (float)(l.y - vh / 2);
            clamp();
            if (jump) scroll = scroll_to;
        }
    }

    // the links whose start is on show
    void visible_links(std::vector<int> &out, float at) const
    {
        int a = lay.line_at((int32_t)at), b = lay.line_at((int32_t)at + view_h());
        if (b < lay.n) b++;
        kmd::links_on(style(), buf, len, lay, a, b, out);
    }

    void pick_link(int dir)
    {
        if (!laid) return;
        std::vector<int> v;
        visible_links(v, scroll_to);
        int k = -1;
        for (int i = 0; i < (int)v.size(); i++) if (v[i] == pick) k = i;
        if (k < 0) {
            if (!v.empty()) pick = dir > 0 ? v.front() : v.back();
            else page(dir);
        } else if (k + dir >= 0 && k + dir < (int)v.size()) pick = v[k + dir];
        else {   // past the ones on show: the next screen, and its first (or last) link
            float before = scroll_to;
            page(dir);
            if (scroll_to != before) {
                visible_links(v, scroll_to);
                for (int i = 0; i < (int)v.size(); i++) {
                    int c = dir > 0 ? v[i] : v[v.size() - 1 - i];
                    if (dir > 0 ? c > pick : c < pick) { pick = c; break; }
                }
            }
        }
        // keep it on show
        if (pick >= 0) {
            int i = lay.line_of((uint32_t)pick);
            if (i < lay.n) {
                const kmd::Line &l = lay.lines[i];
                if (l.y < scroll_to || l.y + l.h > scroll_to + view_h()) { scroll_to = (float)(l.y - view_h() / 3); clamp(); }
            }
        }
        dirty = true;
    }

    void follow_pick()
    {
        int a, b;
        if (pick < 0 || !kmd::link_key(buf, len, pick, &a, &b)) return;
        uint8_t m[KL_MAX];
        int n = b - a > KL_MAX - 2 ? KL_MAX - 2 : b - a;
        m[0] = (uint8_t)rev, m[1] = (uint8_t)(rev >> 8);
        memcpy(m + 2, buf + a, n);
        if (send) send(KL_FOLLOW, m, n + 2);
    }

    void page(int n)
    {
        scroll_to += (float)n * (view_h() - 36);
        clamp();
        dirty = true;
    }

    void command(uint8_t c, int32_t v)
    {
        switch (c) {
            case KC_SCROLL: scroll_to += (float)v; clamp(); break;
            case KC_PAGE: page(v); break;
            case KC_TOP: scroll_to = 0; break;
            case KC_END: scroll_to = (float)max_scroll(); break;
            case KC_ANCHOR:
                if (!laid) anchor = (uint32_t)v;
                else { int i = lay.line_of((uint32_t)v); scroll_to = i < lay.n ? (float)(lay.lines[i].y - 4) : 0; clamp(); }
                break;
            case KC_CURSOR:
                if (!laid) cursor = v;
                else follow_cursor((uint32_t)v, false);
                break;
            case KC_LINK: pick_link(v > 0 ? 1 : -1); break;
            case KC_FOLLOW: follow_pick(); break;
            case KC_UNPICK: pick = -1; break;
            case KC_REPORT: pos_off = 0xFFFFFFFF; break;
        }
        dirty = true;
    }

    void frame(uint8_t type, const uint8_t *p, int n)
    {
        heard = now | 1;
        switch (type) {
            case KL_STATE: {
                if (n < (int)sizeof(KState)) return;
                KState s;
                memcpy(&s, p, sizeof s);
                if (memcmp(&s, &st, sizeof s)) dirty = true;
                st = s;
                have_state = true;
                view = s.view == KV_HOME ? KV_HOME : doc_view;
                if (s.view != KV_HOME && s.rev != rev) {   // a document it hasn't got
                    static uint32_t behind;
                    if (!behind) behind = now | 1;
                    else if (now - behind > 700) { behind = 0; ask_again(); }
                }
                return;
            }
            case KL_HOME:
                if (n < (int)sizeof(KHome)) return;
                memcpy(&home, p, sizeof home);
                dirty = true;
                return;
            case KL_DOC: {
                if (n < 11) return;
                rev = (uint16_t)(p[0] | p[1] << 8);
                total = (int)kl_get32(p + 2);
                doc_view = p[6];
                anchor = kl_get32(p + 7);
                if (total > cap) total = cap;
                len = 0;
                complete = total == 0;
                laid = false;
                cursor = -1;
                pick = -1;
                scroll = scroll_to = 0;
                data_at = now | 1;
                if (complete) relayout();
                return;
            }
            case KL_DATA: {
                if (n < 6) return;
                uint16_t r = (uint16_t)(p[0] | p[1] << 8);
                uint32_t off = kl_get32(p + 2);
                if (r != rev || complete) return;
                if ((int)off != len) { ask_again(); return; }
                int k = n - 6;
                if (len + k > total) k = total - len;
                memcpy(buf + len, p + 6, k);
                len += k;
                data_at = now | 1;
                if (len >= total) { complete = true; relayout(); }
                return;
            }
            case KL_CMD:
                if (n < 5) return;
                command(p[0], (int32_t)kl_get32(p + 1));
                return;
        }
    }

    // a finger on the screen
    void touch(bool d, int x, int y)
    {
        if (d && !down) { sx = x; sy = ly = y; t0 = now; moved = false; }
        if (d && down) {
            if (abs(y - sy) > 8 || abs(x - sx) > 8) moved = true;
            if (moved && view != KV_HOME) {
                dragging = true;
                scroll_to -= (float)(y - ly);
                clamp();
                scroll = scroll_to;
                dirty = true;
            }
            ly = y;
        }
        if (!d && down) {
            if (send) send(KL_TOUCH, nullptr, 0);
            if (!moved && now - t0 < 600) tap(sx, sy);
            dragging = false;
        }
        down = d;
    }

    void tap(int x, int y)
    {
        if (view == KV_HOME) {   // a row: open that app
            int r = (y - HOME_ROWS) / HOME_RH;
            if (y >= HOME_ROWS && r >= 0 && r < 5) {
                char k[8];
                snprintf(k, sizeof k, "app:%d", r + 1);
                uint8_t m[12] = {(uint8_t)rev, (uint8_t)(rev >> 8)};
                memcpy(m + 2, k, strlen(k));
                if (send) send(KL_FOLLOW, m, 2 + (int)strlen(k));
            }
            return;
        }
        if (y >= TOP && laid) {
            int lk = kmd::link_at(style(), buf, len, lay, x - MX - (doc_view == KV_CARD ? 10 : 0), (int32_t)(y - TOP + scroll - card_offset()));
            if (lk >= 0) { pick = lk; dirty = true; follow_pick(); return; }
        }
        int16_t m[2] = {(int16_t)x, (int16_t)y};
        if (send) send(KL_TAP, m, 4);
    }

    // easing, and what part is on show (said again when it changes)
    bool tick(float dt)
    {
        relayout();
        if (complete && !laid) relayout();
        if (!complete && view != KV_HOME && data_at && now - data_at > 500) { data_at = now | 1; ask_again(); }
        bool moving = false;
        if (!dragging && fabsf(scroll - scroll_to) > 0.4f) { scroll = th::approach(scroll, scroll_to, 14, dt); dirty = moving = true; }
        else if (!dragging && scroll != scroll_to) { scroll = scroll_to; dirty = true; }
        if (laid && view != KV_HOME && !moving && now - pos_at > 120) {
            int i = lay.line_at((int32_t)scroll + 2);
            uint32_t off = i < lay.n ? lay.lines[i].off : (uint32_t)len;
            int ms = max_scroll();
            int pct = lay.height > 0 ? (int)(((int)scroll + view_h()) * 100 / (lay.height > 1 ? lay.height : 1)) : 100;
            if (pct > 100 || ms == 0) pct = 100;
            uint8_t fl = (uint8_t)((scroll >= ms - 2 ? KP_END : 0) | (pick >= 0 ? KP_PICKED : 0));
            if (off != pos_off || pct != pos_pct || fl != pos_flags || rev != pos_rev) {
                pos_off = off, pos_pct = (uint8_t)pct, pos_flags = fl, pos_rev = rev, pos_at = now;
                uint8_t m[8] = {(uint8_t)rev, (uint8_t)(rev >> 8)};
                kl_put32(m + 2, off);
                m[6] = (uint8_t)pct, m[7] = fl;
                if (send) send(KL_POS, m, 8);
            }
        }
        return moving || dragging;
    }

    // ---------------------------------------------------------------- drawing
    static constexpr int HOME_ROWS = 96, HOME_RH = 28;

    void header(Gfx &g) const
    {
        char b[64];
        const char *app = APP_NAMES[st.app < KA_COUNT ? st.app : 0];
        kui::text(g, MX, 7, app, afont::SMALL_B, th::DIM);
        int x = MX + kui::width(afont::SMALL_B, app) + 8;
        int rx = W - MX;
        if (st.now) {
            kui::fmt_hm(st.now, b, sizeof b);
            kui::text(g, rx, 7, b, afont::SMALL_B, th::DIM, kui::RIGHT);
            rx -= kui::width(afont::SMALL_B, b) + 10;
        }
        if (have_state && now - heard > 3000) { kui::text(g, rx, 7, "Cardputer?", afont::SMALL, th::BAD, kui::RIGHT); rx -= 70; }
        else if (st.right[0]) {
            kui::text(g, rx, 7, st.right, afont::SMALL, th::FAINT, kui::RIGHT);
            rx -= kui::width(afont::SMALL, st.right) + 10;
        }
        kui::text_fit(g, x, 7, st.title, afont::SMALL, th::FAINT, rx - x - 6);
        g.fill(0, TOP - 4, W, 1, kui::RULE);
    }

    void draw_doc(Gfx &g) const
    {
        kmd::Style s = style();
        int sc = (int)lroundf(scroll);
        int x0 = MX + (doc_view == KV_CARD ? 10 : 0), top = TOP + card_offset();
        if (laid && len > 0) {
            int i = lay.line_at(sc - 6);
            for (; i < lay.n; i++) {
                const kmd::Line &l = lay.lines[i];
                int y = top + l.y - sc;
                if (y > H + 6) break;
                kmd::draw_line(g, s, buf, len, l, x0, y, pick, lay.cols);
            }
            int ms = max_scroll();
            if (ms > 0) {
                int vh = view_h(), bh = vh * vh / (lay.height + 8);
                if (bh < 16) bh = 16;
                int by = TOP + (vh - bh) * sc / ms;
                g.fill(W - 4, by, 2, bh, kui::BAR);
            }
        } else if (complete && len == 0) {
            kui::text(g, W / 2, 110, "Nothing here", afont::BODY, th::FAINT, kui::CENTER);
        }
        g.fill(0, 0, W, TOP - 4, th::BG);   // the page slides under the header
        header(g);
    }

    void draw_home(Gfx &g) const
    {
        char b[64];
        kui::text(g, MX, 7, "MicroKnowledge", afont::SMALL_B, th::DIM);
        int rx = W - MX;
        if (st.now) {
            kui::fmt_hm(st.now, b, sizeof b);
            kui::text(g, rx, 7, b, afont::SMALL_B, th::DIM, kui::RIGHT);
            rx -= kui::width(afont::SMALL_B, b) + 10;
        }
        if (st.battery >= 0) kui::battery(g, rx - 18, 10, st.battery, st.flags & KF_CHARGING);
        const char *hello = "Library";
        if (st.now) {
            int h = (int)((st.now / 3600) % 24);
            hello = h < 5 ? "Good night" : h < 12 ? "Good morning" : h < 18 ? "Good afternoon" : "Good evening";
        }
        kui::text(g, MX, 30, hello, afont::H1, th::TEXT);
        kui::text_fit(g, MX, 58, home.cont[0] ? home.cont : "An offline library: nothing here needs the internet", afont::SMALL, th::DIM, W - 2 * MX);
        if (home.line[0]) kui::text_fit(g, MX, 74, home.line, afont::SMALL, th::FAINT, W - 2 * MX);
        for (int i = 0; i < 5; i++) {
            int y = HOME_ROWS + i * HOME_RH;
            bool on = home.sel == i + 1;
            if (on) g.sround(MX - 6, y, W - 2 * MX + 12, HOME_RH - 3, 6, kui::SEL_BG);
            const KTile &t = home.tile[i];
            kui::text(g, MX + 2, y + 5, APP_NAMES[i + 1], afont::BODY_B, on ? th::TEXT : th::DIM);
            int nx = MX + 2 + 112;
            kui::text_fit(g, nx, y + 7, t.stat, afont::SMALL, on ? th::TEXT : th::FAINT, 112);
            kui::text_fit(g, W - MX - 2, y + 7, t.sub, afont::SMALL, on ? th::DIM : th::FAINT, 80, kui::RIGHT);
            if (t.progress >= 0) kui::progress(g, nx, y + HOME_RH - 8, 112, t.progress, on ? th::TEXT : th::FAINT);
        }
    }

    void draw(Gfx &g) const
    {
        g.fill(0, 0, W, H, th::BG);
        if (view == KV_HOME) draw_home(g);
        else draw_doc(g);
    }
};

}  // namespace kcyd
