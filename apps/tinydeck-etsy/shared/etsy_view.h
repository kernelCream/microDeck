// TinyDeck Etsy, the CYD's picture: a status line, a fixed header (title, a figure on the right, a
// line under it) and a body that scrolls under it. Laid out once per panel, then drawn a band at a
// time (only the rows a band covers are touched). Compiles for the CYD and for the PC preview.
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
constexpr int STATUS_H = 20;
constexpr int BODY_Y = 76;        // the body scrolls from here down
constexpr int BODY_H = H - BODY_Y;

constexpr uint16_t c565(uint8_t r, uint8_t g, uint8_t b) { return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)); }
// the deck's dark appearance (TinyDeck Home's theme): true black, grey layers, system colours
constexpr uint16_t BG = c565(0, 0, 0);
constexpr uint16_t CARD = c565(28, 28, 30);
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
    c565(242, 101, 34),    // the app's own colour (Etsy orange), kept for the name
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

// one laid-out row of the body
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

class View {
public:
    Panel panel;
    std::vector<Row> rows;
    int contentH = 0;
    bool have = false;

    int maxScroll() const { return std::max(0, contentH - BODY_H + 8); }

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
                    if (kw + vw + 12 <= maxW) {
                        rows.push_back({y, 19, fBody(), EC_DIM, x, k, v, p.color, fBold()});
                        y += 19;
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

    // Draws the screen rows [y0, y0 + spr.height()) into spr, the body scrolled by `scroll` pixels.
    void drawBand(LGFX_Sprite &spr, int y0, const Status &st, int scroll) const
    {
        int bh = spr.height();
        spr.fillScreen(BG);
        spr.setTextWrap(false);
        auto inBand = [&](int top, int h) { return top < y0 + bh && top + h > y0; };
        // the status line
        if (inBand(0, STATUS_H) && st.have) {
            spr.setFont(fBody());
            spr.setTextDatum(lgfx::middle_left);
            spr.setTextColor(col(EC_DIM));
            int cy = 10 - y0;
            int x = W - MX;
            spr.setTextDatum(lgfx::middle_right);
            if (st.s.battery <= 100) {
                char b[8];
                snprintf(b, sizeof b, "%d%%", st.s.battery);
                spr.setTextColor(col(st.s.battery <= 15 ? EC_BAD : EC_DIM));
                spr.drawString(b, x, cy);
                x -= spr.textWidth(b) + 10;
            }
            if (st.s.flags & EF_TIME) {
                char c[8];
                snprintf(c, sizeof c, "%d:%02d", st.s.hour, st.s.minute);
                spr.setTextColor(col(EC_TEXT));
                spr.drawString(c, x, cy);
                x -= spr.textWidth(c) + 10;
            }
            const char *state = (st.s.flags & EF_SYNCING) ? "Syncing" : (st.s.flags & EF_OFFLINE) ? "Offline" : (st.s.flags & EF_ERROR) ? "Sync error" : nullptr;
            if (state) {
                spr.setTextColor(col((st.s.flags & EF_SYNCING) ? EC_DIM : EC_BAD));
                spr.drawString(state, x, cy);
                x -= spr.textWidth(state) + 10;
            }
            spr.setTextDatum(lgfx::middle_left);
            spr.setTextColor(col(EC_DIM));
            spr.drawString(fit(spr, st.s.where, x - MX - 4).c_str(), MX, cy);
        }
        if (!have) {   // nothing from the Cardputer yet
            if (inBand(80, 90)) {
                spr.setTextDatum(lgfx::middle_center);
                spr.setFont(fTitle());
                spr.setTextColor(col(EC_ACCENT));
                spr.drawString("Etsy", W / 2, 110 - y0);
                spr.setFont(fBody());
                spr.setTextColor(col(EC_DIM));
                spr.drawString("Waiting for the Cardputer...", W / 2, 140 - y0);
            }
            return;
        }
        // the header: title with its figure on the right, the line under it
        if (inBand(STATUS_H, BODY_Y - STATUS_H)) {
            int ty = 37 - y0;
            int rw = 0;
            spr.setFont(fTitle());
            if (!panel.right.empty()) {
                spr.setTextDatum(lgfx::middle_right);
                spr.setTextColor(col(panel.rightColor));
                spr.drawString(panel.right.c_str(), W - MX, ty);
                rw = spr.textWidth(panel.right.c_str()) + 12;
            }
            spr.setTextDatum(lgfx::middle_left);
            spr.setTextColor(col(EC_TEXT));
            spr.drawString(fit(spr, panel.title, W - 2 * MX - rw).c_str(), MX, ty);
            if (!panel.sub.empty()) {
                spr.setFont(fBody());
                spr.setTextColor(col(EC_DIM));
                spr.drawString(fit(spr, panel.sub, W - 2 * MX).c_str(), MX, 60 - y0);
            }
            spr.drawFastHLine(MX, BODY_Y - 4 - y0, W - 2 * MX, LINE);
        }
        // the body, clipped to its own area
        int clipTop = std::max(0, BODY_Y - y0);
        if (clipTop >= bh) return;
        spr.setClipRect(0, clipTop, W, bh - clipTop);
        for (const Row &r : rows) {
            int top = BODY_Y + r.y - scroll;
            if (!inBand(top, r.h)) continue;
            int cy = top + r.h / 2 - y0;
            spr.setFont(r.font);
            spr.setTextDatum(lgfx::middle_left);
            spr.setTextColor(col(r.color));
            spr.drawString(r.text.c_str(), r.x, cy);
            if (!r.right.empty()) {
                spr.setFont(r.rfont);
                spr.setTextDatum(lgfx::middle_right);
                spr.setTextColor(col(r.rcolor));
                spr.drawString(r.right.c_str(), W - MX, cy);
            }
        }
        // where the body is, when it doesn't all fit
        int ms = maxScroll();
        if (ms > 0) {
            int th = std::max(16, BODY_H * BODY_H / (contentH + 8));
            int tY = BODY_Y + (BODY_H - th) * std::min(scroll, ms) / ms;
            if (inBand(tY, th)) spr.fillRect(W - 4, tY - y0, 2, th, LINE);
        }
        spr.clearClipRect();
    }
};

}  // namespace etv
