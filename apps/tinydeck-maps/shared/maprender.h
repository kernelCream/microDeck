// TinyDeck Maps: draws a view of the map into an 8-bit frame. Shared by the CYD (the map), the
// Cardputer (its overview) and the PC preview.
//
// The view is a centre in world units and a zoom (fractional: it animates). The level whose zmin is
// the highest at or under the zoom gives the tiles; a tile that isn't here yet is stood in for by a
// coarser one that is (vector data scales), and is reported so it can be asked for.
//
// Each tile is drawn clipped to its own square (its margin overlaps the neighbours, so lines and
// casings meet cleanly), in passes: areas, casings, fills, bridges. Labels go last, over everything,
// most important first, none overlapping.
#pragma once
#include <stdint.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include "mapfmt.h"
#include "mapstyle.h"
#include "maptext.h"
#include "raster.h"

namespace mrender {

using namespace mapfmt;
static const double MAP_PI = 3.14159265358979323846;
using raster::P;

// one label buffer for everyone (labels are drawn one at a time)
inline mtext::Label *new_label() { static mtext::Label l; return &l; }

// a trail's or a camp's marker centred at (x, y): a green disc with two peaks, an orange one with a tent
inline void trail_marker(raster::Frame &f, float x, float y, uint8_t cls, float k = 1)
{
    using raster::P;
    uint8_t bg = cls == P_CAMP ? mstyle::C_CAMP : mstyle::C_TRAIL_MARK, fg = mstyle::C_MARK_EDGE;
    raster::disc(f, x, y, 8.4f * k, fg);
    raster::disc(f, x, y, 7.0f * k, bg);
    if (cls == P_CAMP) {
        P t[3] = {{x - 4.8f * k, y + 3.6f * k}, {x + 4.8f * k, y + 3.6f * k}, {x, y - 4.4f * k}};
        raster::fill_convex(f, t, 3, fg);
        P d[3] = {{x - 1.6f * k, y + 3.6f * k}, {x + 1.6f * k, y + 3.6f * k}, {x, y - 0.2f * k}};
        raster::fill_convex(f, d, 3, bg);
    } else {
        P a[3] = {{x - 5.4f * k, y + 3.6f * k}, {x + 1.8f * k, y + 3.6f * k}, {x - 1.8f * k, y - 4.0f * k}};
        P b[3] = {{x - 0.4f * k, y + 3.6f * k}, {x + 5.4f * k, y + 3.6f * k}, {x + 2.5f * k, y - 1.4f * k}};
        raster::fill_convex(f, a, 3, fg);
        raster::fill_convex(f, b, 3, fg);
    }
}

struct Pack {
    Header hdr;
    Level lv[MAX_LEVELS];
    int nlv = 0;
    bool ok = false;
    // the level drawn at display zoom z
    int level_for(float z) const
    {
        int best = 0;
        for (int i = 0; i < nlv; i++)
            if (lv[i].zmin <= z) best = i;
        return best;
    }
    bool has(int li, int tx, int ty) const
    {
        const Level &l = lv[li];
        return tx >= l.tx0 && ty >= l.ty0 && tx < l.tx0 + l.nx && ty < l.ty0 + l.ny;
    }
};

// where the tiles come from (the CYD's cache, the Cardputer's SD reader, a file on the PC)
struct Source {
    virtual const Tile *tile(int li, int tx, int ty) = 0;   // nullptr: not here (yet), or empty
    virtual ~Source() {}
};

struct View {
    double cx, cy;     // centre, world units
    float z;           // zoom
};

struct Need { uint8_t li; uint16_t tx, ty; };

inline double ppu_of(float z) { return exp2((double)z - 24.0); }   // pixels per world unit

// world <-> lat / lon, metres
inline double lat_of(double y) { return atan(sinh(MAP_PI * (1 - 2 * y / 4294967296.0))) * 180 / MAP_PI; }
inline double lon_of(double x) { return x / 4294967296.0 * 360 - 180; }
inline double metres_per_px(double y, float z) { return 40075016.686 * cos(lat_of(y) * MAP_PI / 180) / exp2((double)z + 8); }

class Renderer {
public:
    raster::Frame fr;
    raster::Filler filler;
    mtext::Label &lab = *new_label();
    bool night = false;
    bool labels = true;
    bool buildings = true;
    float label_scale = 1;    // the overview draws fewer labels
    bool markers = true;      // trails' and camps' markers (the overview leaves them out)
    // corners kept clear of labels (the scale, the credit): width x height, bottom left and bottom right
    int clear_bl_w = 0, clear_bl_h = 0, clear_br_w = 0, clear_br_h = 0;

    // after render(): the tiles of the drawn level that weren't here, nearest the centre first
    Need need[16];
    int nneed = 0;
    int level = 0;
    // after render(): the trail and camp markers drawn (to tap)
    struct Mark { int16_t x, y; uint8_t cls; uint32_t id; };
    static const int MAXM = 32;
    Mark marks[MAXM];
    int nmarks = 0;
    // the marker nearest (x, y) within r px: its index in marks, or -1
    int mark_at(float x, float y, float r) const
    {
        int best = -1;
        float bd = r * r;
        for (int i = 0; i < nmarks; i++) {
            float dx = marks[i].x - x, dy = marks[i].y - y, d = dx * dx + dy * dy;
            if (d < bd) bd = d, best = i;
        }
        return best;
    }

    void render(uint8_t *px, int w, int h, const View &v, const Pack &pk, Source &src)
    {
        fr.px = px, fr.w = w, fr.h = h;
        fr.clip_all();
        fr.clear(mstyle::C_LAND);
        nneed = 0;
        ncand = 0;
        nplaced = 0;
        nmarks = 0;
        if (!pk.ok) return;
        z = v.z;
        ppu = ppu_of(v.z);
        left = v.cx - w * 0.5 / ppu;
        top = v.cy - h * 0.5 / ppu;
        level = pk.level_for(v.z);
        const Level &L = pk.lv[level];
        double span = exp2(32.0 - L.t);
        int tx0 = (int)floor(left / span), ty0 = (int)floor(top / span);
        int tx1 = (int)floor((left + w / ppu) / span), ty1 = (int)floor((top + h / ppu) / span);
        // what to draw, and with what
        struct Job { const Tile *t; int li; int x0, y0, x1, y1; } jobs[16];
        int nj = 0;
        for (int ty = ty0; ty <= ty1; ty++)
            for (int tx = tx0; tx <= tx1; tx++) {
                if (nj >= 16) break;
                if (!pk.has(level, tx, ty)) continue;
                Job j;
                j.x0 = (int)lround((tx * span - left) * ppu);
                j.x1 = (int)lround(((tx + 1) * span - left) * ppu);
                j.y0 = (int)lround((ty * span - top) * ppu);
                j.y1 = (int)lround(((ty + 1) * span - top) * ppu);
                j.li = level;
                j.t = src.tile(level, tx, ty);
                if (!j.t) {
                    if (nneed < 16) need[nneed++] = {(uint8_t)level, (uint16_t)tx, (uint16_t)ty};
                    for (int li = level - 1; li >= 0 && !j.t; li--) {   // a coarser stand-in
                        int sh = L.t - pk.lv[li].t;
                        if (pk.has(li, tx >> sh, ty >> sh)) { j.t = src.tile(li, tx >> sh, ty >> sh); j.li = li; }
                    }
                    if (!j.t) continue;
                }
                jobs[nj++] = j;
            }
        // nearest the centre first
        for (int i = 1; i < nneed; i++)
            for (int k = i; k > 0 && dist_need(need[k], span, v) < dist_need(need[k - 1], span, v); k--) std::swap(need[k], need[k - 1]);
        for (int pass = 0; pass < 4; pass++)
            for (int i = 0; i < nj; i++) {
                fr.clip(jobs[i].x0, jobs[i].y0, jobs[i].x1, jobs[i].y1);
                draw_tile(*jobs[i].t, pass);
            }
        fr.clip_all();
        if (labels) {
            for (int i = 0; i < nj; i++) gather_labels(*jobs[i].t, jobs[i].x0, jobs[i].y0, jobs[i].x1, jobs[i].y1);
            place_labels();
        }
    }

    // screen position of a world point
    void to_screen(double x, double y, float *sx, float *sy) const { *sx = (float)((x - left) * ppu), *sy = (float)((y - top) * ppu); }

    // The named street nearest to the screen point (sx, sy), within r px, and the neighbourhood
    // around it; uses the tiles the last render drew. Out: Latin-1 strings.
    void nearest(Source &src, const Pack &pk, float sx, float sy, float r, char *street, int sn, char *hood, int hn)
    {
        street[0] = hood[0] = 0;
        if (!pk.ok) return;
        float best = r * r, hbest = 1e30f;
        double wx = left + sx / ppu, wy = top + sy / ppu;
        // streets: the drawn level
        for (int li = level; li >= 0; li--) {
            const Level &L = pk.lv[li];
            double span = exp2(32.0 - L.t);
            int tx = (int)floor(wx / span), ty = (int)floor(wy / span);
            const Tile *t = pk.has(li, tx, ty) ? src.tile(li, tx, ty) : nullptr;
            if (!t) continue;
            set_tile(*t);
            Walker w(*t);
            Feature f;
            while (w.next(f)) {
                if (!is_road(f.cls) || f.name < 0) continue;
                Points p(f.body, f.end);
                int n = (int)p.count();
                float ax = 0, ay = 0;
                for (int i = 0; i < n; i++) {
                    p.next();
                    float bx, by;
                    scr(p.x, p.y, &bx, &by);
                    if (i) {
                        float d = seg_d2(sx, sy, ax, ay, bx, by);
                        if (d < best) {
                            best = d;
                            int len;
                            const char *s = t->str(f.name, &len);
                            if (len >= sn) len = sn - 1;
                            memcpy(street, s, len);
                            street[len] = 0;
                        }
                    }
                    ax = bx, ay = by;
                }
            }
            break;
        }
        // the neighbourhood: the nearest such label at a level that has them
        for (int li = pk.nlv - 1; li >= 0; li--) {
            const Level &L = pk.lv[li];
            double span = exp2(32.0 - L.t);
            int ctx = (int)floor(wx / span), cty = (int)floor(wy / span);
            bool any = false;
            for (int dy = -1; dy <= 1; dy++)
                for (int dx = -1; dx <= 1; dx++) {
                    const Tile *t = pk.has(li, ctx + dx, cty + dy) ? src.tile(li, ctx + dx, cty + dy) : nullptr;
                    if (!t) continue;
                    any = true;
                    double ox = (ctx + dx) * span, oy = (cty + dy) * span, unit = span / 4096;
                    Walker w(*t);
                    Feature f;
                    while (w.next(f)) {
                        if ((f.cls != P_NEIGHBOURHOOD && f.cls != P_SUBURB) || f.name < 0) continue;
                        Points p(f.body, f.end);
                        p.next();
                        double ddx = ox + p.x * unit - wx, ddy = oy + p.y * unit - wy;
                        float d = (float)(ddx * ddx + ddy * ddy) * (f.cls == P_SUBURB ? 2.0f : 1.0f);
                        if (d < hbest) {
                            hbest = d;
                            int len;
                            const char *s = t->str(f.name, &len);
                            if (len >= hn) len = hn - 1;
                            memcpy(hood, s, len);
                            hood[len] = 0;
                        }
                    }
                }
            if (any && hood[0]) break;
        }
    }

private:
    float z = 12;
    double ppu = 1, left = 0, top = 0;
    // the tile being drawn: screen = (ox + local * k)
    float tox, toy, tk;

    double dist_need(const Need &n, double span, const View &v)
    {
        double dx = (n.tx + 0.5) * span - v.cx, dy = (n.ty + 0.5) * span - v.cy;
        return dx * dx + dy * dy;
    }
    void set_tile(const Tile &t)
    {
        double span = exp2(32.0 - t.t);
        tox = (float)((t.tx * span - left) * ppu);
        toy = (float)((t.ty * span - top) * ppu);
        tk = (float)(span / 4096 * ppu);
    }
    inline void scr(int32_t x, int32_t y, float *sx, float *sy) const { *sx = tox + x * tk, *sy = toy + y * tk; }
    static float seg_d2(float px, float py, float ax, float ay, float bx, float by)
    {
        float dx = bx - ax, dy = by - ay, l2 = dx * dx + dy * dy;
        float t = l2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / l2 : 0;
        t = t < 0 ? 0 : t > 1 ? 1 : t;
        float qx = ax + t * dx - px, qy = ay + t * dy - py;
        return qx * qx + qy * qy;
    }

    // ------------------------------------------------------------ geometry
    void draw_tile(const Tile &t, int pass)
    {
        set_tile(t);
        Walker w(t);
        Feature f;
        while (w.next(f)) {
            if (is_area(f.cls)) {
                if (pass == 0) draw_area(f);
            } else if (is_line(f.cls)) {
                if (pass > 0) draw_line(f, pass);
            } else break;   // points come last
        }
    }

    void draw_area(const Feature &f)
    {
        if (f.cls == A_BUILDING && (!buildings || z < 15.5f)) return;
        fill_rows(f, mstyle::area_color(f.cls), fr.cy0, fr.cy1, 0);
    }
    // the polygon's rows [y0, y1); if its edges overflow the pool, half the rows at a time
    void fill_rows(const Feature &f, uint8_t c, int y0, int y1, int depth)
    {
        if (y0 >= y1) return;
        filler.begin(y0, y1);
        gather(f);
        if (filler.overflow && y1 - y0 > 1 && depth < 12) {
            int mid = (y0 + y1) / 2;
            fill_rows(f, c, y0, mid, depth + 1);
            fill_rows(f, c, mid, y1, depth + 1);
            return;
        }
        filler.fill(fr, c);
    }
    __attribute__((noinline)) void gather(const Feature &f)
    {
        Points p(f.body, f.end);
        int nr = (int)p.count();
        for (int r = 0; r < nr; r++) {
            int n = (int)p.count();
            p.x = p.y = 0;   // each ring starts from the tile's corner
            P first, prev;
            for (int i = 0; i < n; i++) {
                p.next();
                P q;
                scr(p.x, p.y, &q.x, &q.y);
                if (i == 0) first = q;
                else filler.edge(prev, q);
                prev = q;
            }
            if (n > 2) filler.edge(prev, first);
        }
    }

    // pass 1: casings (and water, tunnels); 2: fills (and rail); 3: bridges, casing then fill
    void draw_line(const Feature &f, int pass)
    {
        const mstyle::LineStyle &st = mstyle::line(f.cls);
        float w = mstyle::width(st, z);
        if (w <= 0) return;
        if (f.cls == L_TRAIL) {   // dashes, on a soft light line closer in
            if (pass == 1 && z >= 13.5f) stroke(f, w + 2.4f, st.casing);
            else if (pass == 2) dashed(f, w, st.fill);
            return;
        }
        bool bridge = (f.fl & FL_BRIDGE) && is_road(f.cls) && z >= 15.5f;   // further out, a bridge is just road
        bool tunnel = (f.fl & FL_TUNNEL) && is_road(f.cls);
        bool water = f.cls == L_RIVER || f.cls == L_STREAM;
        bool rail = f.cls == L_RAIL || f.cls == L_SUBWAY;
        bool white = f.cls == L_SERVICE || f.cls == L_MINOR || f.cls == L_TERTIARY || f.cls == L_SECONDARY || f.cls == L_PRIMARY;
        uint8_t fill = tunnel ? mstyle::C_TUNNEL : st.fill, casing = tunnel ? mstyle::C_TUNNEL_CASE : st.casing;
        bool cased = w >= 2.2f && !water && !rail && f.cls != L_PATH && f.cls != L_RUNWAY;
        if (!cased && white && !night) fill = casing;   // thin white streets would vanish on light land
        float cw = cased ? (w < 5 ? 1.0f : 1.4f) : 0;
        if (pass == 3) {
            if (!bridge) return;
            stroke(f, w + 2 * cw + 1, casing);
            stroke(f, w, fill);
            return;
        }
        if (bridge) return;
        if (pass == 1) {
            if (water) stroke(f, w, fill);
            else if (cased) stroke(f, w + 2 * cw, casing);
            return;
        }
        if (water) return;
        stroke(f, w, fill);
    }

    void stroke(const Feature &f, float w, uint8_t c)
    {
        Points p(f.body, f.end);
        int n = (int)p.count();
        bool round = w >= 2.4f;
        P a = {0, 0};
        float r = w * 0.5f;
        for (int i = 0; i < n; i++) {
            p.next();
            P b;
            scr(p.x, p.y, &b.x, &b.y);
            if (i == 0) {
                if (round) raster::disc(fr, b.x, b.y, r, c);
            } else raster::segment(fr, a, b, w, c, round);
            a = b;
        }
    }
    // the line in dashes; the pattern carries on round the bends
    void dashed(const Feature &f, float w, uint8_t c)
    {
        Points p(f.body, f.end);
        int n = (int)p.count();
        float on = w * 2.4f + 3.5f, period = on + w * 1.4f + 2.5f, phase = 0;
        bool round = w >= 2.4f;
        P a = {0, 0};
        for (int i = 0; i < n; i++) {
            p.next();
            P b;
            scr(p.x, p.y, &b.x, &b.y);
            if (i) {
                float dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
                bool off = raster::fmx(a.x, b.x) < fr.cx0 - w || raster::fmn(a.x, b.x) > fr.cx1 + w || raster::fmx(a.y, b.y) < fr.cy0 - w ||
                           raster::fmn(a.y, b.y) > fr.cy1 + w;
                if (off || len < 0.01f) phase = fmodf(phase + len, period);   // (kept within one period: floats stay exact)
                else
                    for (float t = 0; t < len;) {
                        float step = phase < on ? on - phase : period - phase;
                        float e = t + (step > 0.05f ? step : 0.05f);
                        if (e > len) e = len;
                        if (phase < on) raster::segment(fr, {a.x + dx * t / len, a.y + dy * t / len}, {a.x + dx * e / len, a.y + dy * e / len}, w, c, round);
                        phase += e - t;
                        if (phase >= period) phase -= period;
                        t = e;
                    }
            }
            a = b;
        }
    }

    // ------------------------------------------------------------ labels
    struct Cand {
        float pri;
        uint8_t cls, kind;      // kind: 0 point, 1 along a line
        const char *s;
        uint8_t n;
        float x, y, ang, room;  // room: the straight length available (lines)
        uint32_t id;            // a trail's or camp's number
    };
    static const int MAXC = 200, MAXP = 64;
    Cand cand[MAXC];
    int ncand = 0;
    struct Box { int16_t x0, y0, x1, y1; const char *s; uint8_t n; float cx, cy; };
    Box placed[MAXP];
    int nplaced = 0;

    bool point_shows(uint8_t cls, int rank) const
    {
        float zz = z;
        switch (cls) {
            case P_CITY: return zz < 15.5f;
            case P_TOWN: return zz >= (rank <= 2 ? 9.5f : 11.5f) && zz < 16.5f;
            case P_SUBURB: return zz >= 12 && zz < 16.5f;
            case P_NEIGHBOURHOOD: return zz >= 13.5f && zz < 18;
            case P_AIRPORT: return zz >= 10.5f;
            case P_STATION: return zz >= 14.5f;
            case P_PARK: case P_WATER: case P_CAMPUS: return true;   // the tool put it in tiles where it is big enough
            case P_POI: return zz >= (rank <= 8 ? 15.2f : rank <= 11 ? 16.2f : 17.2f);
            case P_TRAIL: return markers && zz >= (rank <= 4 ? 12 : rank <= 6 ? 13 : 14);   // tools/mkmap.py marker_zoom
            case P_CAMP: return markers && zz >= 12;
            default: return false;
        }
    }

    void gather_labels(const Tile &t, int x0, int y0, int x1, int y1)
    {
        set_tile(t);
        Walker w(t);
        Feature f;
        while (w.next(f)) {
            if (f.name < 0 || ncand >= MAXC) continue;
            int len;
            const char *s = t.str(f.name, &len);
            if (len <= 0) continue;
            if (is_point(f.cls)) {
                int rank = rank_of(f.fl);
                if (!point_shows(f.cls, rank)) continue;
                Points p(f.body, f.end);
                p.next();
                float sx, sy;
                scr(p.x, p.y, &sx, &sy);
                if (sx < x0 || sx >= x1 || sy < y0 || sy >= y1) continue;   // its own tile places it
                if (sx < -40 || sy < -10 || sx > fr.w + 40 || sy > fr.h + 10) continue;
                bool mark = f.cls == P_TRAIL || f.cls == P_CAMP;
                float pri = rank + (f.cls == P_POI ? 3.0f : 0) + (f.cls == P_CITY ? -2.0f : 0) + (mark ? -3.0f : 0);
                cand[ncand++] = {pri, f.cls, 0, s, (uint8_t)len, sx, sy, 0, 0, mark ? varint(p.p, p.end) : 0};
            } else if (is_line(f.cls)) {
                if (z < mstyle::road_label_zoom(f.cls) || f.cls == L_RAIL || f.cls == L_SUBWAY) continue;
                // the longest straight run on screen (and in this tile)
                Points p(f.body, f.end);
                int n = (int)p.count();
                float ax = 0, ay = 0, best = 0, bx0 = 0, by0 = 0, bx1 = 0, by1 = 0;
                for (int i = 0; i < n; i++) {
                    p.next();
                    float bx, by;
                    scr(p.x, p.y, &bx, &by);
                    if (i) {
                        float mx = (ax + bx) * 0.5f, my = (ay + by) * 0.5f;
                        if (mx >= x0 && mx < x1 && my >= y0 && my < y1 && mx > 8 && my > 8 && mx < fr.w - 8 && my < fr.h - 8) {
                            float dx = bx - ax, dy = by - ay, l = dx * dx + dy * dy;
                            if (l > best) best = l, bx0 = ax, by0 = ay, bx1 = bx, by1 = by;
                        }
                    }
                    ax = bx, ay = by;
                }
                if (best < 30 * 30) continue;
                float ang = atan2f(by1 - by0, bx1 - bx0);
                if (ang > (float)MAP_PI / 2) ang -= (float)MAP_PI;
                if (ang < -(float)MAP_PI / 2) ang += (float)MAP_PI;
                static const float PRI[] = {14, 6, 99, 13, 12, 10, 99, 99, 8.5f, 7, 5, 99, 2, 1, 9};
                float pri = f.cls >= L_STREAM && f.cls <= L_TRAIL ? PRI[f.cls - L_STREAM] : 99;
                cand[ncand++] = {pri, f.cls, 1, s, (uint8_t)len, (bx0 + bx1) * 0.5f, (by0 + by1) * 0.5f, ang, sqrtf(best), 0};
            }
        }
    }

    bool clash(int x0, int y0, int x1, int y1, const char *s, int n, float cx, float cy, float same_r)
    {
        for (int i = 0; i < nplaced; i++) {
            const Box &b = placed[i];
            if (x0 < b.x1 && x1 > b.x0 && y0 < b.y1 && y1 > b.y0) return true;
            if (same_r > 0 && b.n == n && !memcmp(b.s, s, n)) {
                float dx = b.cx - cx, dy = b.cy - cy;
                if (dx * dx + dy * dy < same_r * same_r) return true;
            }
        }
        return false;
    }

    void place_labels()
    {
        if (clear_bl_w) placed[nplaced++] = {0, (int16_t)(fr.h - clear_bl_h), (int16_t)clear_bl_w, (int16_t)fr.h, "", 0, -999, -999};
        if (clear_br_w) placed[nplaced++] = {(int16_t)(fr.w - clear_br_w), (int16_t)(fr.h - clear_br_h), (int16_t)fr.w, (int16_t)fr.h, "", 0, -999, -999};
        // most important first (a small insertion sort: there are few)
        for (int i = 1; i < ncand; i++) {
            Cand c = cand[i];
            int j = i - 1;
            while (j >= 0 && cand[j].pri > c.pri) { cand[j + 1] = cand[j]; j--; }
            cand[j + 1] = c;
        }
        int limit = nplaced + (int)((MAXP - 2) * label_scale);
        for (int i = 0; i < ncand && nplaced < limit; i++) {
            const Cand &c = cand[i];
            if (c.cls == P_TRAIL || c.cls == P_CAMP) { place_marker(c); continue; }
            int font = mtext::S, track = 0;
            bool upper = false, dot = false;
            uint8_t ramp = mstyle::R_POI, dotc = mstyle::C_POI_DOT;
            switch (c.cls) {
                case P_CITY: font = mtext::L, ramp = mstyle::R_PLACE; break;
                case P_TOWN: font = mtext::M, ramp = mstyle::R_PLACE; break;
                case P_SUBURB: case P_NEIGHBOURHOOD: font = mtext::SB, ramp = mstyle::R_HOOD, upper = true, track = 1; break;
                case P_AIRPORT: font = mtext::SB, ramp = mstyle::R_POI; break;
                case P_STATION: ramp = mstyle::R_POI, dot = true, dotc = mstyle::C_STATION_DOT; break;
                case P_PARK: ramp = mstyle::R_PARK; break;
                case P_WATER: case L_RIVER: case L_STREAM: ramp = mstyle::R_WATER; break;
                case P_CAMPUS: ramp = mstyle::R_POI; break;
                case P_POI: ramp = mstyle::R_POI, dot = true; break;
                case L_TRAIL: ramp = mstyle::R_PARK; break;
                case L_MOTORWAY: case L_TRUNK: font = mtext::SB, ramp = mstyle::R_MOTOR; break;
                default: ramp = mstyle::R_ROAD; break;
            }
            if (!lab.make(c.s, c.n, font, upper, track)) continue;
            if (c.kind == 1) {
                if (lab.w + 10 > c.room) continue;
                float ca = fabsf(cosf(c.ang)), sa = fabsf(sinf(c.ang));
                float ex = ca * lab.w * 0.5f + sa * lab.h * 0.5f, ey = sa * lab.w * 0.5f + ca * lab.h * 0.5f;
                int x0 = (int)(c.x - ex), x1 = (int)(c.x + ex), y0 = (int)(c.y - ey), y1 = (int)(c.y + ey);
                if (x0 < 2 || y0 < 2 || x1 > fr.w - 2 || y1 > fr.h - 2) continue;
                if (clash(x0, y0, x1, y1, c.s, c.n, c.x, c.y, 170)) continue;
                mtext::put(fr, lab, c.x, c.y, c.ang, ramp);
                add(x0, y0, x1, y1, c);
            } else {
                float cx = dot ? c.x + 5 + lab.w * 0.5f - 2 : c.x, cy = c.y;
                int x0 = (int)(cx - lab.w * 0.5f) - (dot ? 7 : 0), x1 = (int)(cx + lab.w * 0.5f);
                int y0 = (int)(cy - lab.h * 0.5f), y1 = (int)(cy + lab.h * 0.5f);
                if (x0 < 1 || y0 < 1 || x1 > fr.w - 1 || y1 > fr.h - 1) {
                    if (!dot) continue;
                    cx = c.x - 5 - lab.w * 0.5f + 2;   // the other side
                    x0 = (int)(cx - lab.w * 0.5f), x1 = (int)(cx + lab.w * 0.5f) + 7;
                    if (x0 < 1 || x1 > fr.w - 1 || y0 < 1 || y1 > fr.h - 1) continue;
                }
                if (clash(x0, y0, x1, y1, c.s, c.n, c.x, c.y, 120)) continue;
                if (dot) {
                    raster::disc(fr, c.x, c.y, 3.4f, (uint8_t)(ramp));   // a halo for the dot
                    raster::disc(fr, c.x, c.y, 2.4f, dotc);
                }
                mtext::put(fr, lab, cx, cy, 0, ramp);
                add(x0, y0, x1, y1, c);
            }
        }
    }
    // a trail's or camp's marker (unless another is on that spot), then its name beside it if there's room
    void place_marker(const Cand &c)
    {
        if (c.x < 8 || c.y < 8 || c.x > fr.w - 8 || c.y > fr.h - 8) return;
        for (int i = 0; i < nmarks; i++)
            if (fabsf(marks[i].x - c.x) < 15 && fabsf(marks[i].y - c.y) < 15) return;
        trail_marker(fr, c.x, c.y, c.cls);
        if (nmarks < MAXM) marks[nmarks++] = {(int16_t)c.x, (int16_t)c.y, c.cls, c.id};
        add((int)c.x - 8, (int)c.y - 8, (int)c.x + 8, (int)c.y + 8, c);
        if (z < 13.5f || !lab.make(c.s, c.n, mtext::S)) return;   // further out, the markers alone
        float cx = c.x + 11 + lab.w * 0.5f;
        int x0 = (int)(cx - lab.w * 0.5f), x1 = (int)(cx + lab.w * 0.5f), y0 = (int)(c.y - lab.h * 0.5f), y1 = (int)(c.y + lab.h * 0.5f);
        if (x1 > fr.w - 1) {   // the other side
            cx = c.x - 11 - lab.w * 0.5f;
            x0 = (int)(cx - lab.w * 0.5f), x1 = (int)(cx + lab.w * 0.5f);
        }
        if (x0 < 1 || x1 > fr.w - 1 || y0 < 1 || y1 > fr.h - 1 || clash(x0, y0, x1, y1, c.s, c.n, c.x, c.y, 120)) return;
        mtext::put(fr, lab, cx, c.y, 0, c.cls == P_CAMP ? mstyle::R_POI : mstyle::R_PARK);
        add(x0, y0, x1, y1, c);
    }
    void add(int x0, int y0, int x1, int y1, const Cand &c)
    {
        if (nplaced >= MAXP) return;
        placed[nplaced++] = {(int16_t)(x0 - 3), (int16_t)(y0 - 1), (int16_t)(x1 + 3), (int16_t)(y1 + 1), c.s, c.n, c.x, c.y};
    }
};

// ---------------------------------------------------------------- overlays

// the scale: a short bar, a round length ("500 ft", "0.5 mi", "200 m"), bottom left
inline void scale_bar(raster::Frame &f, double world_y, float z, bool imperial, int x, int y)
{
    double mpp = metres_per_px(world_y, z);
    static const double STEPS_FT[] = {50, 100, 200, 500, 1000, 2000};
    static const double STEPS_MI[] = {0.5, 1, 2, 5, 10, 20, 50};
    static const double STEPS_M[] = {20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000};
    double best_m = 0;
    char txt[24] = "";
    const int MAXPX = 80;
    if (imperial) {
        for (double ft : STEPS_FT)
            if (ft * 0.3048 / mpp <= MAXPX) { best_m = ft * 0.3048; snprintf(txt, sizeof txt, "%d ft", (int)ft); }
        for (double mi : STEPS_MI)
            if (mi * 1609.344 / mpp <= MAXPX) { best_m = mi * 1609.344; snprintf(txt, sizeof txt, mi < 1 ? "%.1f mi" : "%.0f mi", mi); }
    } else {
        for (double m : STEPS_M)
            if (m / mpp <= MAXPX) { best_m = m; if (m < 1000) snprintf(txt, sizeof txt, "%d m", (int)m); else snprintf(txt, sizeof txt, "%d km", (int)(m / 1000)); }
    }
    if (best_m <= 0) return;
    int len = (int)(best_m / mpp + 0.5);
    f.rect(x - 1, y - 1, len + 2, 4, mstyle::C_SCALE_HALO);
    f.rect(x, y, len, 2, mstyle::C_SCALE);
    f.rect(x - 1, y - 6, 3, 6, mstyle::C_SCALE_HALO);
    f.rect(x, y - 5, 1, 5, mstyle::C_SCALE);
    f.rect(x + len - 1, y - 6, 3, 6, mstyle::C_SCALE_HALO);
    f.rect(x + len, y - 5, 1, 5, mstyle::C_SCALE);
    mtext::Label &l = *new_label();
    if (l.make(txt, (int)strlen(txt), mtext::SB)) mtext::put(f, l, x + 4 + l.w * 0.5f, y - 4 - l.h * 0.5f, 0, mstyle::R_UI);
}
// a pin: a drop with a white dot, its tip at (x, y)
inline void pin(raster::Frame &f, float x, float y)
{
    raster::P tri[3] = {{x - 5.6f, y - 15}, {x + 5.6f, y - 15}, {x, y}};
    raster::disc(f, x, y - 17, 8.4f, mstyle::C_PIN_EDGE);
    raster::P tri2[3] = {{x - 7, y - 15}, {x + 7, y - 15}, {x, y + 1.5f}};
    raster::fill_convex(f, tri2, 3, mstyle::C_PIN_EDGE);
    raster::disc(f, x, y - 17, 7, mstyle::C_PIN);
    raster::fill_convex(f, tri, 3, mstyle::C_PIN);
    raster::disc(f, x, y - 17, 2.6f, mstyle::C_PIN_DOT);
}

// the copyright the data's licence asks for, small in a corner
inline void attribution(raster::Frame &f)
{
    const char *s = "\xA9 OpenStreetMap";
    mtext::Label &l = *new_label();
    if (l.make(s, (int)strlen(s), mtext::S)) mtext::put(f, l, f.w - 3 - l.w * 0.5f, f.h - 2 - l.h * 0.5f, 0, mstyle::R_HOOD);
}

}  // namespace mrender
