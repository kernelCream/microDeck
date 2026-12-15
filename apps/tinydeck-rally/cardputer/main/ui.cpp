#include "ui.h"
#include "gfx.h"
#include "lcd.h"
#include "board.h"
#include "game.h"
#include "input.h"
#include "wire.h"
#include "esp_heap_caps.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

namespace ui {
namespace {

Screen s_panel(LCD_W, LCD_H, 15);
constexpr int MW = 116, MX = 1, MY = 1;   // the map: a square in the top left
uint16_t *s_map;                          // MW x MW, panel byte order
float s_mx0, s_mz0, s_mscale;             // world -> map
bool s_map_ok;

inline uint16_t sw(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }
inline void to_map(float x, float z, int *px, int *py)
{
    *px = MX + (int)((x - s_mx0) * s_mscale);
    *py = MY + MW - 1 - (int)((z - s_mz0) * s_mscale);   // north up
}

void fmt_time(char *b, int n, float t)
{
    if (t < 0) t = 0;
    int m = (int)(t / 60);
    snprintf(b, n, "%d:%05.2f", m, t - m * 60);
}

void draw_note(Gfx &g, int x, int y, int w, const PaceNote *n, float dist)
{
    uint16_t bg = n->grade <= 2 ? 0x9000 : n->grade <= 4 ? 0x8320 : 0x2945;
    if (n->flags & NF_FINISH) bg = 0x0320;
    g.round(x, y, w, 30, 5, bg);
    char b[24];
    if (n->flags & NF_FINISH) snprintf(b, sizeof b, "FINISH");
    else if (n->dir == 0) snprintf(b, sizeof b, "%s", (n->flags & NF_JUMP) ? "JUMP!" : "CREST");
    else if (n->grade == 0) snprintf(b, sizeof b, "%s HAIRPIN", n->dir < 0 ? "L" : "R");
    else snprintf(b, sizeof b, "%s %d", n->dir < 0 ? "LEFT" : "RIGHT", n->grade);
    g.text(x + 5, y + 10, b, &F::FreeSansBold9pt7b, col::TEXT, lgfx::middle_left);
    // the arrow
    if (n->dir != 0) {
        int ax = x + w - 14, ay = y + 10;
        int d = n->dir;
        g.tri(ax + d * 7, ay, ax - d * 3, ay - 6, ax - d * 3, ay + 6, col::YEL);
    }
    b[0] = 0;
    if (n->flags & NF_TIGHTENS) strcat(b, "tightens ");
    if (n->flags & NF_OPENS) strcat(b, "opens ");
    if (n->flags & NF_LONG) strcat(b, "long ");
    if (n->flags & NF_DONTCUT) strcat(b, "don't cut ");
    if (n->flags & NF_CAUTION) strcat(b, "caution");
    g.text(x + 5, y + 23, b, &F::Font0, 0xFFE0, lgfx::middle_left);
    char db[12];
    snprintf(db, sizeof db, "%dm", (int)fmaxf(0, dist));
    g.text(x + w - 4, y + 23, db, &F::Font0, col::TEXT, lgfx::middle_right);
}

}  // namespace

void init()
{
    s_map = (uint16_t *)heap_caps_malloc(MW * MW * 2, MALLOC_CAP_8BIT);
    s_panel.begin(&lcd::dev());
}

void invalidate() { s_panel.invalidate(); }

void stage_changed()
{
    s_map_ok = false;
    const Stage &st = g_stage;
    if (!s_map || !st.pt) return;
    float w = st.maxx - st.minx, h = st.maxz - st.minz;
    float size = fmaxf(w, h) * 1.08f + 40;
    s_mscale = MW / size;
    s_mx0 = (st.minx + st.maxx) / 2 - size / 2;
    s_mz0 = (st.minz + st.maxz) / 2 - size / 2;
    // the land, shaded by its slopes
    struct C3 { float r, g, b; };
    C3 base = st.theme == TH_SNOW ? C3{150, 160, 178} : st.theme == TH_DESERT ? C3{150, 102, 60} : C3{48, 82, 42};
    float cell = 1 / s_mscale;
    for (int py = 0; py < MW; py++)
        for (int px = 0; px < MW; px++) {
            float x = s_mx0 + (px + 0.5f) * cell, z = s_mz0 + (MW - 1 - py + 0.5f) * cell;
            float hh = st.natural(x, z), hx = st.natural(x + cell, z) - hh, hz = st.natural(x, z + cell) - hh;
            float l = 0.75f + (-hx * 0.6f - hz * 0.5f) / cell * 0.9f + hh * 0.002f;
            l = fmaxf(0.35f, fminf(1.4f, l));
            uint16_t c = lgfx::color565((uint8_t)fminf(255, base.r * l), (uint8_t)fminf(255, base.g * l), (uint8_t)fminf(255, base.b * l));
            s_map[py * MW + px] = sw(c);
        }
    // the road
    auto plot = [&](int x, int y, uint16_t c) {
        x -= MX, y -= MY;
        if (x >= 0 && y >= 0 && x < MW && y < MW) s_map[y * MW + x] = sw(c);
    };
    uint16_t rc = st.theme == TH_TARMAC ? 0xE71C : st.theme == TH_SNOW ? 0x2945 : 0xFFDB;
    for (float s = 0; s < st.length; s += cell * 0.5f) {
        RoadPt p = st.at(s);
        int x, y;
        to_map(p.x, p.z, &x, &y);
        uint16_t c = s < st.start_s || s > st.finish_s ? 0x8410 : rc;
        plot(x, y, c);
        plot(x + 1, y, c);
        plot(x, y + 1, c);
    }
    // the start (green), the splits (yellow), the finish (red)
    auto mark = [&](float s, uint16_t c) {
        RoadPt p = st.at(s);
        int x, y;
        to_map(p.x, p.z, &x, &y);
        for (int dy = -2; dy <= 2; dy++)
            for (int dx = -2; dx <= 2; dx++) plot(x + dx, y + dy, c);
    };
    mark(st.start_s, 0x07E0);
    mark(st.split_s[0], 0xFFE0);
    mark(st.split_s[1], 0xFFE0);
    mark(st.finish_s, 0xF800);
    s_map_ok = true;
    s_panel.invalidate();
}

void render()
{
    using namespace game;
    const Car &c = car;
    const Stage &st = g_stage;
    s_panel.render([&](Gfx &g) {
        g.fill(0, 0, LCD_W, LCD_H, col::BG);
        // ---- the map, with the ghost and you
        if (s_map_ok) {
            g.image(MX, MY, MW, MW, s_map);
            float gx, gy, gz, gh, gp, gr;
            int x, y;
            if (S.ghost && phase == PH_RACE && ghost_pose(race_t, &gx, &gy, &gz, &gh, &gp, &gr)) {
                to_map(gx, gz, &x, &y);
                g.circle(x, y, 2, 0x5DFF);
            }
            to_map(c.pos.x, c.pos.z, &x, &y);
            float h = c.heading_deg() * 0.0174533f;
            float fx = sinf(h), fz = cosf(h);
            int x0 = x + (int)(fx * 6), y0 = y - (int)(fz * 6);
            int x1 = x + (int)(-fx * 3 + fz * 3.5f), y1 = y - (int)(-fz * 3 - fx * 3.5f);
            int x2 = x + (int)(-fx * 3 - fz * 3.5f), y2 = y - (int)(-fz * 3 + fx * 3.5f);
            g.tri(x0, y0, x1, y1, x2, y2, 0xFFE0);
        }
        g.frame(MX - 1, MY - 1, MW + 2, MW + 2, 3, col::LINE);
        const int RX = 121, RWD = LCD_W - RX - 2;
        char b[32];
        // ---- the clock
        float t = phase == PH_FINISHED ? finish_t : race_t + penalty;
        if (phase == PH_COUNTDOWN) t = 0;
        fmt_time(b, sizeof b, t);
        g.text(RX + 2, 12, b, &F::FreeSansBold12pt7b, phase == PH_FINISHED ? 0x07E0 : col::TEXT, lgfx::middle_left);
        // the split against your best (green: faster)
        float best = S.best[stage_idx];
        int last = split_t[1] > 0 ? 1 : split_t[0] > 0 ? 0 : -1;
        if (phase == PH_FINISHED && best > 0) {
            float d = finish_t - (new_pb ? 0 : best);
            if (new_pb) snprintf(b, sizeof b, "NEW BEST!");
            else snprintf(b, sizeof b, "%+.2f", d);
            g.text(RX + 2, 31, b, &F::Font2, new_pb || d < 0 ? col::GRN : col::RED, lgfx::middle_left);
        } else if (last >= 0 && S.best_split[stage_idx][last] > 0) {
            float d = split_t[last] - S.best_split[stage_idx][last];
            snprintf(b, sizeof b, "S%d %+.2f", last + 1, d);
            g.text(RX + 2, 31, b, &F::Font2, d < 0 ? col::GRN : col::RED, lgfx::middle_left);
        } else if (best > 0) {
            fmt_time(b + 3, sizeof b - 3, best);
            memcpy(b, "PB ", 3);
            g.text(RX + 2, 31, b, &F::Font2, col::DIM, lgfx::middle_left);
        }
        if (penalty > 0) {
            snprintf(b, sizeof b, "+%.0fs", penalty);
            g.text(LCD_W - 3, 31, b, &F::Font0, col::ORA, lgfx::middle_right);
        }
        // ---- speed and gear
        snprintf(b, sizeof b, "%d", (int)fabsf(c.speed * 3.6f));
        g.text(RX + 2, 52, b, &F::FreeSansBold18pt7b, col::TEXT, lgfx::middle_left);
        g.text(RX + 60, 60, "km/h", &F::Font0, col::DIM, lgfx::middle_left);
        const char *gear_s = c.gear < 0 ? "R" : c.gear == 0 ? "N" : nullptr;
        if (!gear_s) { snprintf(b, sizeof b, "%d", c.gear); gear_s = b; }
        g.round(LCD_W - 26, 40, 24, 26, 4, S.manual ? 0x7C1F : col::CARD2);
        g.text(LCD_W - 14, 53, gear_s, &F::FreeSansBold12pt7b, col::TEXT, lgfx::middle_center);
        // ---- the revs: a bar that goes red at the top, a shift light
        float r = fminf(1, c.rpm / REDLINE);
        int bw = (int)(r * RWD);
        g.fill(RX, 70, RWD, 7, col::CARD);
        g.fill(RX, 70, bw, 7, r > 0.92f ? col::RED : r > 0.8f ? col::YEL : col::GRN);
        if (c.rpm > 6900 && S.manual) g.round(LCD_W - 26, 40, 24, 26, 4, col::RED), g.text(LCD_W - 14, 53, gear_s, &F::FreeSansBold12pt7b, col::TEXT, lgfx::middle_center);
        g.fill(RX, 78, (int)(c.boost * RWD), 2, 0x5DFF);   // turbo boost
        // ---- the next pace note
        const PaceNote *n[2];
        float d[2];
        int k = (phase == PH_RACE || phase == PH_COUNTDOWN) ? upcoming_notes(n, d, 2) : 0;
        if (k > 0) {
            draw_note(g, RX, 84, RWD, n[0], d[0]);
            if (k > 1 && d[1] - d[0] < 35) {   // "into" the next one
                char nb[24];
                if (n[1]->dir == 0) snprintf(nb, sizeof nb, "into %s", (n[1]->flags & NF_JUMP) ? "jump" : "crest");
                else if (n[1]->grade == 0) snprintf(nb, sizeof nb, "into %s hairpin", n[1]->dir < 0 ? "L" : "R");
                else snprintf(nb, sizeof nb, "into %s %d", n[1]->dir < 0 ? "L" : "R", n[1]->grade);
                g.text(RX + 2, 120, nb, &F::Font0, col::DIM, lgfx::middle_left);
            }
        }
        if (phase == PH_COUNTDOWN) {
            int sec = (int)ceilf(countdown - 0.5f);
            snprintf(b, sizeof b, "%s", sec > 0 ? (sec == 3 ? "3" : sec == 2 ? "2" : "1") : "GO");
            g.round(RX, 84, RWD, 30, 5, 0x0000);
            g.text(RX + RWD / 2, 99, b, &F::FreeSansBold12pt7b, sec > 0 ? col::YEL : col::GRN, lgfx::middle_center);
        }
        if (phase == PH_FINISHED) {
            int m = medal_for(stage_idx, finish_t);
            g.round(RX, 84, RWD, 30, 5, medal_colour(m));
            snprintf(b, sizeof b, "%s", m ? medal_name(m) : "Finished");
            g.text(RX + RWD / 2, 94, b, &F::FreeSansBold9pt7b, 0x0000, lgfx::middle_center);
            g.text(RX + RWD / 2, 108, "Enter: again  `: menu", &F::Font0, 0x0000, lgfx::middle_center);
        }
        // ---- the bottom strip: how far along, the damage
        int px0 = 1, pw = MW;
        float prog = st.finish_s > st.start_s ? (s_along - st.start_s) / (st.finish_s - st.start_s) : 0;
        prog = fmaxf(0, fminf(1, prog));
        g.fill(px0, 124, pw, 6, col::CARD);
        g.fill(px0, 124, (int)(prog * pw), 6, 0x2D7F);
        for (int s = 0; s < 2; s++) {
            float sp = (st.split_s[s] - st.start_s) / (st.finish_s - st.start_s);
            g.vline(px0 + (int)(sp * pw), 122, 10, col::YEL);
        }
        if (c.damage > 0.02f) {
            g.text(RX, 130, "DMG", &F::Font0, col::DIM, lgfx::middle_left);
            g.fill(RX + 22, 127, (int)(c.damage * 50), 5, c.damage > 0.6f ? col::RED : col::ORA);
        }
        if (!wire::connected()) g.text(LCD_W - 3, 130, "no Core 2", &F::Font0, col::RED, lgfx::middle_right);
        else if (cyd_fps >= 0) { snprintf(b, sizeof b, "%d fps", cyd_fps); g.text(LCD_W - 3, 130, b, &F::Font0, col::FAINT, lgfx::middle_right); }
        if (paused) {
            g.round(60, 50, 120, 34, 6, 0x0000);
            g.frame(60, 50, 120, 34, 6, col::TEXT);
            g.text(120, 62, "PAUSED", &F::FreeSansBold9pt7b, col::TEXT, lgfx::middle_center);
            g.text(120, 76, "G0: go on   `: menu", &F::Font0, col::DIM, lgfx::middle_center);
        }
    }, 0, LCD_H, false, [] { lcd::lock(); }, [] { lcd::unlock(); });
}

}  // namespace ui
