// TinyDeck Etsy, the CYD's picture, all to touch. A bar along the top (back, where you are, the time; on
// the tabs, the menu), and under it the page for what the Cardputer has on show:
//   the tabs      To ship / Shipped / Payouts as lists to tap, Account / Instagram as their dashboards,
//                 the tab bar along the bottom
//   an order      the order in full (the panel), previous / next in the bar
//   a document    help, info, totals...; the tools as a grid; Wi-Fi networks to tap; buttons for setup
// A panel (title, a figure on the right, a line under it, and a body that scrolls) is laid out once and
// then drawn a band at a time. Where every control sits is said once (box), for the drawing and for the
// finger alike. Compiles for the CYD and for the PC preview.
#pragma once
#include <LovyanGFX.hpp>
#include <string>
#include <vector>
#include <algorithm>
#include <stdio.h>
#include "etsy_link.h"

namespace etv {

constexpr int W = 320, H = 240;
constexpr int MX = 12;            // side margins
constexpr int TOP = 34;           // the bar along the top
constexpr int TABS = 38;          // the tab bar along the bottom (the tabs page)
constexpr int HEAD_H = 50;        // a panel's header: title and figure, the line under it
constexpr int ROW_H = 46;         // a row in a list
constexpr int PAY_SUM_H = 30;     // the payouts' total, above their list
constexpr int BTN_H = 40;         // the buttons along the bottom (setup, Wi-Fi password, a tool)
constexpr int WIN = 48;           // rows of a list kept here (the Cardputer sends a window of them)
constexpr int TAB_COUNT = 5;

constexpr uint16_t c565(uint8_t r, uint8_t g, uint8_t b) { return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)); }
// the deck's dark appearance (TinyDeck Home's theme): true black, grey layers, system colours
constexpr uint16_t BG = c565(0, 0, 0);
constexpr uint16_t CARD = c565(28, 28, 30);
constexpr uint16_t CARD2 = c565(44, 44, 46);
constexpr uint16_t LINE = c565(44, 44, 46);
constexpr uint16_t COLORS[EC_COUNT] = {
    c565(255, 255, 255),   // text
    c565(152, 152, 159),   // dim
    c565(99, 99, 102),     // faint
    c565(48, 209, 88),     // good
    c565(255, 159, 10),    // warn
    c565(255, 69, 58),     // bad
    c565(10, 132, 255),    // info
    c565(191, 90, 242),    // purple
    c565(242, 101, 34),    // the app's own colour (Etsy orange): the name, and the tab on show
};
inline uint16_t col(int c) { return COLORS[c >= 0 && c < EC_COUNT ? c : 0]; }

namespace F = lgfx::fonts;
inline const lgfx::IFont *fSmall() { return &F::DejaVu9; }
inline const lgfx::IFont *fBody() { return &F::DejaVu12; }
inline const lgfx::IFont *fBold() { return &F::FreeSansBold9pt7b; }
inline const lgfx::IFont *fTitle() { return &F::FreeSansBold12pt7b; }
inline const lgfx::IFont *fBig() { return &F::FreeSansBold18pt7b; }

struct Para { uint8_t style = ES_BODY, color = EC_TEXT, indent = 0; std::string text; };
struct Panel {
    std::string title, sub, right;
    uint8_t rightColor = EC_TEXT;
    std::vector<Para> paras;
};
struct Status { bool have = false; EtStatus s{}; };

// one laid-out row of a panel's body
struct Row {
    int y, h;                    // in the body (before scrolling)
    const lgfx::IFont *font;
    uint8_t color;
    int x;
    std::string text, right;     // right: a value at the right edge (ES_KV)
    uint8_t rcolor;
    const lgfx::IFont *rfont;
};

// Words that fit in maxW pixels per line (a word too long for a line is cut).
inline void wrap(lgfx::LGFXBase &g, const std::string &s, int maxW, std::vector<std::string> &out)
{
    std::string line;
    size_t i = 0, n = s.size();
    while (i <= n) {
        size_t j = s.find(' ', i);
        if (j == std::string::npos) j = n;
        std::string word = s.substr(i, j - i);
        std::string cand = line.empty() ? word : line + " " + word;
        if (g.textWidth(cand.c_str()) <= maxW) line = cand;
        else {
            if (!line.empty()) out.push_back(line);
            line = word;
            while (line.size() > 1 && g.textWidth(line.c_str()) > maxW) {   // a very long word: cut it
                size_t k = line.size();
                while (k > 1 && g.textWidth(line.substr(0, k).c_str()) > maxW) k--;
                out.push_back(line.substr(0, k));
                line = line.substr(k);
            }
        }
        i = j + 1;
    }
    if (!line.empty() || out.empty()) out.push_back(line);
}

// The text cut to fit maxW, with "..." if it had to be.
inline std::string fit(lgfx::LGFXBase &g, const std::string &s, int maxW)
{
    if (g.textWidth(s.c_str()) <= maxW) return s;
    std::string t = s;
    while (!t.empty() && g.textWidth((t + "...").c_str()) > maxW) t.pop_back();
    while (!t.empty() && t.back() == ' ') t.pop_back();
    return t + "...";
}

// ---------------------------------------------------------------- a band of the screen to draw into
struct G {
    LGFX_Sprite &s;
    int y0;   // the band's first row on the screen
    bool rows(int y, int h) const { return y < y0 + s.height() && y + h > y0; }
    void fill(int x, int y, int w, int h, uint16_t c) { if (rows(y, h)) s.fillRect(x, y - y0, w, h, c); }
    void round(int x, int y, int w, int h, int r, uint16_t c) { if (rows(y, h)) s.fillSmoothRoundRect(x, y - y0, w, h, r, c); }
    void hline(int x, int y, int w, uint16_t c) { if (rows(y, 1)) s.drawFastHLine(x, y - y0, w, c); }
    void circle(int x, int y, int r, uint16_t c) { if (rows(y - r - 1, 2 * r + 3)) s.fillSmoothCircle(x, y - y0, r, c); }
    void wline(int x0, int y0_, int x1, int y1, float w, uint16_t c)
    {
        int t = std::min(y0_, y1) - 3, b = std::max(y0_, y1) + 3;
        if (rows(t, b - t)) s.drawWideLine(x0, y0_ - y0, x1, y1 - y0, w, c);
    }
    // text with a datum (middle_left, middle_right, middle_center, ...) at y
    void text(const std::string &t, int x, int y, const lgfx::IFont *f, uint16_t c, lgfx::textdatum_t d = lgfx::middle_left)
    {
        if (t.empty() || !rows(y - 20, 40)) return;
        s.setFont(f);
        s.setTextDatum(d);
        s.setTextColor(c);
        s.drawString(t.c_str(), x, y - y0);
    }
    int width(const std::string &t, const lgfx::IFont *f) { s.setFont(f); return s.textWidth(t.c_str()); }
    std::string fitTo(const std::string &t, const lgfx::IFont *f, int w) { s.setFont(f); return fit(s, t, w); }
};

// dims rows [ya, yb) of the band to k (0..1): behind the menu
inline void dim(G &g, int ya, int yb, float k)
{
    uint16_t *buf = (uint16_t *)g.s.getBuffer();
    if (!buf) return;
    int w = g.s.width(), h = g.s.height(), m = (int)(k * 256);
    for (int y = ya; y < yb; y++) {
        int r = y - g.y0;
        if (r < 0 || r >= h) continue;
        uint16_t *p = buf + r * w;
        for (int x = 0; x < w; x++) {
            uint16_t v = (uint16_t)((p[x] >> 8) | (p[x] << 8));
            if (!v) continue;
            int rr = ((v >> 11) * m) >> 8, gg = (((v >> 5) & 63) * m) >> 8, bb = ((v & 31) * m) >> 8;
            v = (uint16_t)(rr << 11 | gg << 5 | bb);
            p[x] = (uint16_t)((v >> 8) | (v << 8));
        }
    }
}

// ---------------------------------------------------------------- a panel
class View {
public:
    Panel panel;
    std::vector<Row> rows;
    int contentH = 0;
    bool have = false;

    int maxScroll(int bodyH) const { return std::max(0, contentH - bodyH + 8); }

    void layout(lgfx::LGFXBase &g)
    {
        rows.clear();
        int y = 4;
        bool first = true;
        for (const Para &p : panel.paras) {
            int x = MX + p.indent * 8, maxW = W - MX - x - 4;
            switch (p.style) {
                case ES_GAP: y += 8; break;
                case ES_HEAD: {
                    if (!first) y += 10;
                    g.setFont(fSmall());
                    rows.push_back({y, 14, fSmall(), EC_DIM, x, fit(g, p.text, maxW), "", 0, nullptr});
                    y += 15;
                    break;
                }
                case ES_KV: {
                    size_t t = p.text.find('\t');
                    std::string k = t == std::string::npos ? p.text : p.text.substr(0, t);
                    std::string v = t == std::string::npos ? "" : p.text.substr(t + 1);
                    g.setFont(fBold());
                    int vw = g.textWidth(v.c_str());
                    g.setFont(fBody());
                    int kw = g.textWidth(k.c_str());
                    if (kw >= 16 && kw + vw + 12 <= maxW) {
                        rows.push_back({y, 19, fBody(), EC_DIM, x, k, v, p.color, fBold()});
                        y += 19;
                    } else if (kw < 30) {   // a one-character label (a step's number, a key): the value hangs beside it
                        std::vector<std::string> ls;
                        wrap(g, v, maxW - 28, ls);
                        for (size_t i = 0; i < ls.size(); i++) {
                            rows.push_back({y, 18, fBody(), i ? p.color : EC_DIM, i ? x + 28 : x, i ? ls[i] : k, "", 0, nullptr});
                            if (!i) rows.push_back({y, 18, fBody(), p.color, x + 28, ls[0], "", 0, nullptr});
                            y += 18;
                        }
                    } else {   // too long for one row: the label, then the value under it
                        rows.push_back({y, 17, fBody(), EC_DIM, x, fit(g, k, maxW), "", 0, nullptr});
                        y += 17;
                        g.setFont(fBold());
                        std::vector<std::string> ls;
                        wrap(g, v, maxW, ls);
                        for (auto &l : ls) { rows.push_back({y, 19, fBold(), p.color, x, l, "", 0, nullptr}); y += 19; }
                    }
                    break;
                }
                default: {
                    const lgfx::IFont *f = p.style == ES_SMALL ? fSmall() : p.style == ES_BIG ? fBig()
                                         : (p.style == ES_BOLD || p.style == ES_STATE) ? fBold() : fBody();
                    int h = p.style == ES_SMALL ? 13 : p.style == ES_BIG ? 34 : (p.style == ES_BOLD || p.style == ES_STATE) ? 20 : 17;
                    uint8_t c = p.style == ES_SMALL && p.color == EC_TEXT ? EC_DIM : p.color;
                    g.setFont(f);
                    // a paragraph may hold several lines of its own
                    size_t i = 0;
                    while (i <= p.text.size()) {
                        size_t nl = p.text.find('\n', i);
                        if (nl == std::string::npos) nl = p.text.size();
                        std::string part = p.text.substr(i, nl - i);
                        std::vector<std::string> ls;
                        wrap(g, part, maxW, ls);
                        for (auto &l : ls) { rows.push_back({y, h, f, c, x, l, "", 0, nullptr}); y += h; }
                        i = nl + 1;
                    }
                    if (p.style == ES_SMALL) y += 2;
                }
            }
            first = false;
        }
        contentH = y + 4;
    }

    // the header (title, the figure on the right, the line under) at y; hint: "Details >" at its right
    void drawHeader(G &g, int y, const char *hint = nullptr) const
    {
        if (!g.rows(y, HEAD_H)) return;
        int ty = y + 14, rw = 0;
        if (!panel.right.empty()) {
            g.text(panel.right, W - MX, ty, fTitle(), col(panel.rightColor), lgfx::middle_right);
            rw = g.width(panel.right, fTitle()) + 12;
        }
        g.text(g.fitTo(panel.title, fTitle(), W - 2 * MX - rw), MX, ty, fTitle(), col(EC_TEXT));
        int hw = 0;
        if (hint) {
            g.text(hint, W - MX, y + 36, fBody(), col(EC_DIM), lgfx::middle_right);
            hw = g.width(hint, fBody()) + 12;
        }
        if (!panel.sub.empty()) g.text(g.fitTo(panel.sub, fBody(), W - 2 * MX - hw), MX, y + 36, fBody(), col(EC_DIM));
        g.hline(MX, y + HEAD_H - 2, W - 2 * MX, LINE);
    }

    // the body between top and bottom, scrolled by `scroll` pixels
    void drawBody(G &g, int top, int bottom, int scroll) const
    {
        int bh = g.s.height();
        int clipTop = std::max(0, top - g.y0), clipBot = std::min(bh, bottom - g.y0);
        if (clipTop >= clipBot) return;
        g.s.setClipRect(0, clipTop, W, clipBot - clipTop);
        for (const Row &r : rows) {
            int rt = top + r.y - scroll;
            if (!g.rows(rt, r.h) || rt >= bottom || rt + r.h <= top) continue;
            int cy = rt + r.h / 2;
            g.text(r.text, r.x, cy, r.font, col(r.color));
            if (!r.right.empty()) g.text(r.right, W - MX, cy, r.rfont, col(r.rcolor), lgfx::middle_right);
        }
        // where the body is, when it doesn't all fit
        int bodyH = bottom - top, ms = maxScroll(bodyH);
        if (ms > 0) {
            int th = std::max(16, bodyH * bodyH / (contentH + 8));
            int tY = top + (bodyH - th) * std::min(scroll, ms) / ms;
            g.fill(W - 4, tY, 2, th, LINE);
        }
        g.s.clearClipRect();
    }
};

// ---------------------------------------------------------------- a list (a window of it)
struct ListRow {
    bool have = false;
    uint8_t color = EC_DIM, flags = 0;
    std::string a, b, c, d;   // orders: buyer, total, items, status; payouts: date, amount; Wi-Fi: name, signal, open
};
struct List {
    uint8_t kind = RK_NONE;
    int total = 0, start = 0;   // the window: rows [start, start + WIN)
    ListRow rows[WIN];
    const ListRow *at(int i) const { return i >= start && i < start + WIN && rows[i - start].have ? &rows[i - start] : nullptr; }
    void clear(uint8_t k, int t, int s)
    {
        kind = k, total = t, start = s;
        for (auto &r : rows) r = ListRow();
    }
};

// ---------------------------------------------------------------- the pages, and what can be tapped
enum Page : uint8_t { P_SPLASH, P_TABS, P_DETAIL, P_DOC, P_WIFI, P_PASS, P_SETUP, P_TOOLS, P_TOOL };
enum Ctl : int {
    C_NONE = -1, C_BACK, C_MENU, C_PREV, C_NEXT, C_HEAD, C_RESCAN,
    C_TAB0, C_BTN0 = C_TAB0 + TAB_COUNT, C_MENU0 = C_BTN0 + 3, C_COUNT = C_MENU0 + 8
};
// the menu's items: a key each (the last closes it)
static const char *const MENU_NAMES[8] = {"Sync now", "Refresh", "Tools", "Wi-Fi", "Info", "Help", "Brightness", "Close"};
static const char MENU_KEYS[8] = {'r', 'f', 't', 'w', 'i', 'h', 'b', 0};
static const char *const TAB_NAMES[TAB_COUNT] = {"To ship", "Shipped", "Payouts", "Account", "Instagram"};
static const char *const TAB_SHORT[TAB_COUNT] = {"To ship", "Shipped", "Payouts", "Account", "Insta"};   // the tab bar's
constexpr int MENU_X = 12, MENU_Y = 52, MENU_CW = 74, MENU_CH = 64;

inline uint8_t pageOf(const EtView &v)
{
    switch (v.screen) {
        case EV_LIST: return P_TABS;
        case EV_DETAIL: return P_DETAIL;
        case EV_DOC: return P_DOC;
        case EV_WIFI_SCAN: return P_WIFI;
        case EV_WIFI_PASS: return P_PASS;
        case EV_SETUP: return P_SETUP;
        case EV_TOOLS: return P_TOOLS;
        case EV_TOOL: return P_TOOL;
        default: return P_SPLASH;
    }
}

struct Box { int x, y, w, h; };

// everything the picture depends on
struct Ui {
    bool linked = false;       // the Cardputer heard from lately
    bool haveView = false;
    EtView v{};
    Status st;
    const View *panel = nullptr;
    const List *list = nullptr;
    float scroll = 0;          // the panel's body
    float lscroll = 0;         // the list
    int pressed = C_NONE;      // the control under a finger
    int pressedRow = -1;       // the row under a finger (or tapped, until the Cardputer answers)
    bool menu = false;         // the menu open over the page
    uint8_t page() const { return haveView ? pageOf(v) : P_SPLASH; }
    bool listTab() const { return page() == P_TABS && v.tab <= RK_PAYOUTS; }
};

inline bool hasBack(const Ui &u)
{
    switch (u.page()) {
        case P_DETAIL: case P_DOC: case P_PASS: case P_TOOLS: case P_TOOL: return true;
        case P_WIFI: return u.v.flags & EVF_CAN_BACK;
        default: return false;
    }
}

inline int buttonCount(const Ui &u) { uint8_t p = u.page(); return p == P_SETUP ? 3 : p == P_PASS ? 2 : p == P_TOOL ? 1 : 0; }
inline const char *buttonName(const Ui &u, int i)
{
    switch (u.page()) {
        case P_SETUP: { static const char *const n[3] = {"Wi-Fi", "Tools", "Info"}; return n[i]; }
        case P_PASS: return i == 0 ? "Connect" : "Networks";
        case P_TOOL: return "Close the tool";
        default: return "";
    }
}

// the panel's area on this page: its header's top (-1: no header) and the body's bottom
inline void panelArea(const Ui &u, int *head, int *bottom)
{
    uint8_t p = u.page();
    *head = TOP;
    *bottom = p == P_TABS ? H - TABS : buttonCount(u) ? H - BTN_H - 12 : H;
}
inline int bodyHeight(const Ui &u) { int hd, b; panelArea(u, &hd, &b); return b - (hd + HEAD_H); }

// the list's rows: their top on the screen (before scrolling) and the bottom they scroll above
inline int listTop(const Ui &u) { return u.page() == P_TABS && u.v.tab == RK_PAYOUTS ? TOP + PAY_SUM_H : TOP; }
inline int listBottom(const Ui &u) { return u.page() == P_TABS ? H - TABS : H; }
inline int listMaxScroll(const Ui &u, int count) { return std::max(0, count * ROW_H + 6 - (listBottom(u) - listTop(u))); }

inline bool box(const Ui &u, int c, Box *b)
{
    if (u.menu) {
        if (c < C_MENU0 || c >= C_MENU0 + 8) return false;
        int i = c - C_MENU0;
        *b = {MENU_X + (i % 4) * MENU_CW, MENU_Y + 28 + (i / 4) * MENU_CH, MENU_CW, MENU_CH};
        return true;
    }
    uint8_t p = u.page();
    switch (c) {
        case C_BACK: if (!hasBack(u)) return false; *b = {0, 0, 100, TOP}; return true;
        case C_MENU: if (p != P_TABS) return false; *b = {W - 48, 0, 48, TOP}; return true;
        case C_PREV: if (p != P_DETAIL) return false; *b = {W - 100, 0, 50, TOP}; return true;
        case C_NEXT: if (p != P_DETAIL) return false; *b = {W - 50, 0, 50, TOP}; return true;
        case C_RESCAN: if (p != P_WIFI) return false; *b = {W - 90, 0, 90, TOP}; return true;
        case C_HEAD:   // the tab's details (Enter): the payouts' totals, the account explained, every Instagram stat
            if (p != P_TABS || u.v.tab < RK_PAYOUTS) return false;
            *b = u.v.tab == RK_PAYOUTS ? Box{0, TOP, W, PAY_SUM_H} : Box{0, TOP, W, HEAD_H};
            return true;
        default: break;
    }
    if (c >= C_TAB0 && c < C_TAB0 + TAB_COUNT) {
        if (p != P_TABS) return false;
        *b = {(c - C_TAB0) * (W / TAB_COUNT), H - TABS, W / TAB_COUNT, TABS};
        return true;
    }
    if (c >= C_BTN0 && c < C_BTN0 + 3) {
        int n = buttonCount(u), i = c - C_BTN0;
        if (i >= n) return false;
        int bw = (W - 2 * MX - (n - 1) * 8) / n;
        *b = {MX + i * (bw + 8), H - BTN_H - 6, bw, BTN_H};
        return true;
    }
    return false;
}

inline int hit(const Ui &u, int x, int y)
{
    for (int c = 0; c < C_COUNT; c++) {
        Box b;
        if (box(u, c, &b) && x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) return c;
    }
    return C_NONE;
}

// the tools' grid: 3 x 3 cells under the bar
inline Box toolCell(int i)
{
    int cw = (W - 2 * 8) / 3, ch = (H - TOP - 8) / 3;
    return {8 + (i % 3) * cw, TOP + 4 + (i / 3) * ch, cw, ch};
}

// the row (list) or cell (tools) under a finger, -1 none
inline int rowAt(const Ui &u, int x, int y)
{
    if (u.menu) return -1;
    uint8_t p = u.page();
    if (p == P_TOOLS) {
        for (int i = 0; i < 9 && i < u.v.count; i++) {
            Box b = toolCell(i);
            if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) return i;
        }
        return -1;
    }
    if (!(u.listTab() || p == P_WIFI)) return -1;
    int t = listTop(u);
    if (y < t || y >= listBottom(u)) return -1;
    int i = (y - t + (int)(u.lscroll + 0.5f)) / ROW_H;
    return i < u.v.count ? i : -1;
}

// ---------------------------------------------------------------- drawing
inline void chevron(G &g, int cx, int cy, bool left, uint16_t c)
{
    int d = left ? 1 : -1;
    g.wline(cx + 3 * d, cy - 7, cx - 4 * d, cy, 2.2f, c);
    g.wline(cx - 4 * d, cy, cx + 3 * d, cy + 7, 2.2f, c);
}

// the right of the top bar: sync state, the time, the battery; returns where it ends
inline int statusRight(G &g, const Ui &u, int x)
{
    if (!u.st.have) return x;
    const EtStatus &s = u.st.s;
    int cy = TOP / 2;
    if (s.battery <= 100) {
        char b[8];
        snprintf(b, sizeof b, "%d%%", s.battery);
        g.text(b, x, cy, fSmall(), col(s.battery <= 15 ? EC_BAD : EC_DIM), lgfx::middle_right);
        x -= g.width(b, fSmall()) + 8;
    }
    if (s.flags & EF_TIME) {
        char c[8];
        snprintf(c, sizeof c, "%d:%02d", s.hour, s.minute);
        g.text(c, x, cy, fBody(), col(EC_TEXT), lgfx::middle_right);
        x -= g.width(c, fBody()) + 8;
    }
    const char *state = (s.flags & EF_SYNCING) ? "Syncing" : (s.flags & EF_OFFLINE) ? "Offline" : (s.flags & EF_ERROR) ? "Sync error" : nullptr;
    if (state) {
        g.text(state, x, cy, fSmall(), col((s.flags & EF_SYNCING) ? EC_DIM : EC_BAD), lgfx::middle_right);
        x -= g.width(state, fSmall()) + 8;
    }
    return x;
}

inline void topBar(G &g, const Ui &u, const char *where)
{
    if (!g.rows(0, TOP)) return;
    uint8_t p = u.page();
    int cy = TOP / 2, left = MX;
    if (hasBack(u)) {
        uint16_t c = u.pressed == C_BACK ? col(EC_TEXT) : col(EC_DIM);
        chevron(g, 14, cy, true, c);
        g.text(p == P_TOOL ? "Tools" : "Back", 25, cy, fBody(), c);
        left = 100;
    }
    int right = W - MX;
    if (p == P_TABS) {   // the menu: three dots
        uint16_t c = u.pressed == C_MENU || u.menu ? col(EC_TEXT) : col(EC_DIM);
        for (int k = -1; k <= 1; k++) g.circle(W - 24 + k * 7, cy, 2, c);
        right = W - 50;
    }
    if (p == P_DETAIL) {   // previous / next order
        bool canPrev = u.v.detail > 0, canNext = u.v.detail + 1 < u.v.count;
        chevron(g, W - 75, cy, true, u.pressed == C_PREV ? col(EC_TEXT) : col(canPrev ? EC_DIM : EC_FAINT));
        chevron(g, W - 25, cy, false, u.pressed == C_NEXT ? col(EC_TEXT) : col(canNext ? EC_DIM : EC_FAINT));
        char n[24];
        snprintf(n, sizeof n, "%d of %d", u.v.detail + 1, u.v.count);
        g.text(n, (left + W - 100) / 2, cy, fBody(), col(EC_DIM), lgfx::middle_center);
        return;
    }
    if (p == P_WIFI) {
        g.text("Rescan", W - MX, cy, fBody(), u.pressed == C_RESCAN ? col(EC_TEXT) : col(EC_DIM), lgfx::middle_right);
        right = W - 96;
    } else right = statusRight(g, u, right);
    if (p == P_TABS && u.v.tab <= RK_PAYOUTS) {   // a list's name and how many (the dashboards have their own title)
        const char *name = TAB_NAMES[u.v.tab];
        g.text(name, MX, cy, fBold(), col(EC_TEXT));
        if (u.v.tab <= RK_SHIPPED && (u.v.flags & EVF_LOADED)) {
            char c[12];
            snprintf(c, sizeof c, "%d", u.v.total);
            g.text(c, MX + g.width(name, fBold()) + 8, cy + 1, fBody(), col(EC_DIM));
        }
    } else if (where && *where) g.text(g.fitTo(where, fBody(), right - left - 8), left, cy, fBody(), col(EC_DIM));
}

inline void tabBar(G &g, const Ui &u)
{
    if (!g.rows(H - TABS, TABS)) return;
    g.hline(0, H - TABS, W, LINE);
    int cw = W / TAB_COUNT;
    for (int i = 0; i < TAB_COUNT; i++) {
        bool on = u.v.tab == i, pressed = u.pressed == C_TAB0 + i;
        uint16_t c = pressed ? col(EC_TEXT) : on ? col(EC_ACCENT) : col(EC_DIM);
        g.text(TAB_SHORT[i], i * cw + cw / 2, H - TABS / 2 - 1, fBody(), c, lgfx::middle_center);
        if (on) g.fill(i * cw + cw / 2 - 10, H - 6, 20, 2, col(EC_ACCENT));
    }
}

inline void listRow(G &g, const Ui &u, int i, int y)
{
    const ListRow *r = u.list ? u.list->at(i) : nullptr;
    bool sel = i == u.v.sel, pressed = i == u.pressedRow;
    if (pressed || sel) g.round(6, y + 2, W - 12, ROW_H - 4, 10, pressed ? CARD2 : CARD);
    if (!r) {   // not here yet: where it will be
        g.round(MX, y + 12, 120, 8, 4, CARD2);
        g.round(MX, y + 28, 190, 6, 3, CARD);
        return;
    }
    uint8_t k = u.list->kind;
    if (k == RK_PAYOUTS) {
        g.text(r->a, MX, y + ROW_H / 2, fBody(), col(EC_TEXT));
        g.text(r->b, W - MX, y + ROW_H / 2, fBold(), col(r->color), lgfx::middle_right);
        return;
    }
    // orders and networks: the name and the figure; under them the items and the status
    int tw = g.width(r->b, fBody());
    g.text(r->b, W - MX, y + 14, fBody(), col(EC_TEXT), lgfx::middle_right);
    int xr = W - MX - tw - 8;
    struct Badge { int flag; const char *t; uint8_t c; };
    static const Badge BADGES[3] = {{RF_GIFT, "G", EC_PURPLE}, {RF_MSG, "M", EC_INFO}, {RF_PERS, "P", EC_WARN}};
    for (const Badge &b : BADGES)
        if (r->flags & b.flag) { g.text(b.t, xr, y + 14, fBold(), col(b.c), lgfx::middle_right); xr -= g.width(b.t, fBold()) + 5; }
    int xl = MX;
    if (r->flags & RF_BLACK) { g.circle(xl + 4, y + 14, 5, c565(170, 170, 180)); g.circle(xl + 4, y + 14, 4, BG); xl += 13; }
    if (r->flags & RF_PURPLE) { g.circle(xl + 4, y + 14, 5, c565(150, 60, 230)); xl += 13; }
    g.text(g.fitTo(r->a.empty() ? std::string("(no name)") : r->a, fBold(), xr - xl - 6), xl, y + 14, fBold(), col(EC_TEXT));
    int dw = r->d.empty() ? 0 : g.width(r->d, fSmall()) + 10;
    if (!r->d.empty()) g.text(r->d, W - MX, y + 33, fSmall(), col(r->color), lgfx::middle_right);
    g.text(g.fitTo(r->c, fSmall(), W - 2 * MX - dw), MX, y + 33, fSmall(), col(EC_DIM));
}

inline void drawList(G &g, const Ui &u)
{
    int top = listTop(u), bottom = listBottom(u), ls = (int)(u.lscroll + 0.5f);
    int clipTop = std::max(0, top - g.y0), clipBot = std::min(g.s.height(), bottom - g.y0);
    if (clipTop >= clipBot) return;
    g.s.setClipRect(0, clipTop, W, clipBot - clipTop);
    for (int i = ls / ROW_H; i < u.v.count; i++) {
        int y = top + i * ROW_H - ls;
        if (y >= bottom) break;
        if (g.rows(y, ROW_H)) listRow(g, u, i, y);
    }
    int ms = listMaxScroll(u, u.v.count);
    if (ms > 0) {
        int vh = bottom - top, th = std::max(16, vh * vh / (u.v.count * ROW_H + 6));
        g.fill(W - 4, top + (vh - th) * std::min(ls, ms) / ms, 2, th, LINE);
    }
    g.s.clearClipRect();
}

// a list with nothing in it (yet): what the panel says
inline void emptyState(G &g, const Ui &u, int y)
{
    if (!u.panel || !u.panel->have) return;
    const Panel &p = u.panel->panel;
    g.text(p.title, W / 2, y, fTitle(), col(u.v.tab == RK_TOSHIP && (u.v.flags & EVF_LOADED) ? EC_GOOD : EC_TEXT), lgfx::middle_center);
    if (!p.sub.empty()) g.text(g.fitTo(p.sub, fBody(), W - 2 * MX), W / 2, y + 26, fBody(), col(EC_DIM), lgfx::middle_center);
    if (!p.paras.empty()) g.text(g.fitTo(p.paras[0].text, fSmall(), W - 2 * MX), W / 2, y + 48, fSmall(), col(p.paras[0].color), lgfx::middle_center);
}

inline void drawTools(G &g, const Ui &u)
{
    for (int i = 0; i < 9 && i < u.v.count; i++) {
        Box b = toolCell(i);
        if (!g.rows(b.y, b.h)) continue;
        bool sel = i == u.v.sel, pressed = i == u.pressedRow;
        if (pressed || sel) g.round(b.x + 3, b.y + 3, b.w - 6, b.h - 6, 12, pressed ? CARD2 : CARD);
        const ListRow *r = u.list && u.list->kind == RK_TOOLS ? u.list->at(i) : nullptr;
        char num[4];
        snprintf(num, sizeof num, "%d", i + 1);
        g.text(r ? r->a : std::string(""), b.x + b.w / 2, b.y + b.h / 2 - 6, fBold(), col(EC_TEXT), lgfx::middle_center);
        g.text(num, b.x + b.w / 2, b.y + b.h / 2 + 16, fSmall(), col(EC_FAINT), lgfx::middle_center);
    }
}

inline void buttons(G &g, const Ui &u)
{
    for (int i = 0; i < buttonCount(u); i++) {
        Box b;
        box(u, C_BTN0 + i, &b);
        bool pressed = u.pressed == C_BTN0 + i;
        g.round(b.x, b.y, b.w, b.h, 12, pressed ? CARD2 : CARD);
        g.text(buttonName(u, i), b.x + b.w / 2, b.y + b.h / 2, fBold(), col(i == 0 ? EC_TEXT : EC_DIM), lgfx::middle_center);
    }
}

inline void drawMenu(G &g, const Ui &u)
{
    dim(g, 0, H, 0.3f);
    int h = 28 + 2 * MENU_CH + 8;
    g.round(MENU_X - 4, MENU_Y, 4 * MENU_CW + 8, h, 16, CARD);
    g.text("Etsy", MENU_X + 10, MENU_Y + 16, fBold(), col(EC_ACCENT));
    for (int i = 0; i < 8; i++) {
        Box b;
        box(u, C_MENU0 + i, &b);
        if (u.pressed == C_MENU0 + i) g.round(b.x + 2, b.y + 2, b.w - 4, b.h - 4, 10, CARD2);
        g.text(MENU_NAMES[i], b.x + b.w / 2, b.y + b.h / 2, fBody(), col(i == 7 ? EC_DIM : EC_TEXT), lgfx::middle_center);
    }
}

// the whole picture, rows [g.y0, g.y0 + band height)
inline void draw(G &g, const Ui &u)
{
    g.s.fillScreen(BG);
    g.s.setTextWrap(false);
    const char *where = u.st.have ? u.st.s.where : "";
    if (!u.linked || !u.panel || (!u.panel->have && !u.haveView)) {   // nothing from the Cardputer yet
        topBar(g, u, where);
        g.text("Etsy", W / 2, 110, fTitle(), col(EC_ACCENT), lgfx::middle_center);
        g.text("Waiting for the Cardputer...", W / 2, 140, fBody(), col(EC_DIM), lgfx::middle_center);
        return;
    }
    uint8_t p = u.page();
    const View &pv = *u.panel;
    int head, bottom;
    panelArea(u, &head, &bottom);
    switch (p) {
        case P_TABS:
            if (u.v.tab == RK_PAYOUTS && pv.have && u.v.count) {   // the total, and the way to the totals by year
                int cy = TOP + PAY_SUM_H / 2;
                if (u.pressed == C_HEAD) g.fill(0, TOP, W, PAY_SUM_H, CARD);
                g.text(pv.panel.right, MX, cy, fBold(), col(EC_GOOD));
                int x = MX + g.width(pv.panel.right, fBold()) + 10;
                g.text(g.fitTo(pv.panel.sub, fSmall(), W - x - 90), x, cy + 1, fSmall(), col(EC_DIM));
                g.text("By year  >", W - MX, cy, fBody(), col(EC_DIM), lgfx::middle_right);
                g.hline(MX, TOP + PAY_SUM_H - 1, W - 2 * MX, LINE);
            }
            if (u.listTab()) {
                if (u.v.count) drawList(g, u);
                else emptyState(g, u, 100);
            } else if (pv.have) {
                if (u.pressed == C_HEAD) g.fill(0, head, W, HEAD_H - 2, CARD);
                pv.drawHeader(g, head, u.v.tab == RK_PAYOUTS + 1 ? "Explained  >" : "All  >");
                pv.drawBody(g, head + HEAD_H, bottom, (int)(u.scroll + 0.5f));
            }
            tabBar(g, u);
            break;
        case P_WIFI:
            if (u.v.flags & EVF_SCANNING) g.text("Scanning...", W / 2, 120, fBody(), col(EC_DIM), lgfx::middle_center);
            else if (!u.v.count) g.text("No networks found", W / 2, 120, fBody(), col(EC_DIM), lgfx::middle_center);
            else drawList(g, u);
            break;
        case P_TOOLS: drawTools(g, u); break;
        default:
            if (pv.have) {
                pv.drawHeader(g, head);
                pv.drawBody(g, head + HEAD_H, bottom, (int)(u.scroll + 0.5f));
            }
            buttons(g, u);
            break;
    }
    topBar(g, u, p == P_WIFI ? "Wi-Fi" : p == P_TOOLS ? "Tools" : where);
    if (u.menu) drawMenu(g, u);
}

}  // namespace etv
