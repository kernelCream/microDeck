#include "maps/draw.h"
#include <math.h>
#include <string.h>

namespace maps {
namespace {
constexpr int LABEL_W = 280, LABEL_H = 26;

// ---------------------------------------------------------------- the look: a day and a night, to go with Tandem's
struct Style { uint32_t fill, edge; float w[5]; };   // the width at zoom 10, 12, 14, 16, 18
struct Palette {
    uint32_t land, water, park, forest, grass, cemetery, campus, hospital, industry, shops, airport, apron, pitch, building;
    uint32_t text, hood, quiet, water_text, park_text, main_text, glow, rail_dot, dot;
    Style line[15];
};
#define W_STREAM {0, 0, 0.8f, 1.4f, 2.6f}
#define W_RIVER {1.0f, 1.5f, 2.4f, 3.8f, 7}
#define W_RUNWAY {0, 1.2f, 3.5f, 11, 40}
#define W_PATH {0, 0, 0, 1.0f, 1.8f}
#define W_SERVICE {0, 0, 0.5f, 2.0f, 5.5f}
#define W_MINOR {0, 0.5f, 1.3f, 4.2f, 10}
#define W_RAIL {0, 0.8f, 1.0f, 1.4f, 2.0f}
#define W_SUBWAY {0, 1.0f, 1.4f, 2.0f, 2.8f}
#define W_TERTIARY {0, 0.9f, 2.6f, 5.6f, 12}
#define W_SECONDARY {0.6f, 1.3f, 3.0f, 6.4f, 13}
#define W_PRIMARY {1.0f, 1.8f, 3.6f, 7.0f, 14}
#define W_LINK {0, 0.9f, 2.0f, 4.2f, 9}
#define W_TRUNK {1.4f, 2.3f, 4.0f, 7.4f, 15}
#define W_MOTORWAY {1.7f, 2.8f, 4.6f, 8.0f, 16}
#define W_TRAIL {0, 1.0f, 1.8f, 2.6f, 3.4f}
const Palette NIGHT = {
    0x121829, 0x1B3D70, 0x17392F, 0x143229, 0x1A3A32, 0x1C3331, 0x25203F, 0x3A2233, 0x171D2F, 0x231F38, 0x1B2338, 0x242E48, 0x1C4638, 0x1E2740,
    0xF0F3FA, 0x8E9BBB, 0xA9B4CC, 0x7FB2F5, 0x7CD49B, 0xFFD48A, 0x0C101D, 0xA98BFF, 0x7E8BAC,
    {{0x1B3D70, 0, W_STREAM}, {0x1B3D70, 0, W_RIVER}, {0x33405F, 0, W_RUNWAY}, {0x4A5470, 0, W_PATH}, {0x2A3450, 0x161D30, W_SERVICE}, {0x36425F, 0x161D30, W_MINOR},
     {0x4C5676, 0, W_RAIL}, {0x8268E0, 0, W_SUBWAY}, {0x445173, 0x161D30, W_TERTIARY}, {0x4F5E86, 0x161D30, W_SECONDARY}, {0x63749F, 0x182036, W_PRIMARY},
     {0xA8763A, 0x33281F, W_LINK}, {0xC2883F, 0x33281F, W_TRUNK}, {0xE09C42, 0x3A2B1E, W_MOTORWAY}, {0xFF9340, 0x2A2220, W_TRAIL}}};
const Palette DAY = {
    0xF6F4EE, 0x9CCDF7, 0xC4EBB4, 0xB5E2A6, 0xD5F0C6, 0xCFE4C8, 0xECE4F7, 0xFBE0E3, 0xEBE8E6, 0xF6EBE0, 0xE4E6F1, 0xD3D6E6, 0xB2E3A8, 0xE6E1D8,
    0x1B2436, 0x7C8296, 0x5E667A, 0x2B73BE, 0x2C8443, 0x9A5C00, 0xFFFFFF, 0x7C5CE0, 0x8B93A8,
    {{0x9CCDF7, 0, W_STREAM}, {0x9CCDF7, 0, W_RIVER}, {0xC4C8DA, 0, W_RUNWAY}, {0xCDBFA8, 0, W_PATH}, {0xFFFFFF, 0xDCD7CC, W_SERVICE}, {0xFFFFFF, 0xD2CCBF, W_MINOR},
     {0xB4B2BA, 0, W_RAIL}, {0x9C84EE, 0, W_SUBWAY}, {0xFFFFFF, 0xCAC3B4, W_TERTIARY}, {0xFFFFFF, 0xC2BAA9, W_SECONDARY}, {0xFFF1BE, 0xDCC27C, W_PRIMARY},
     {0xFFDB8C, 0xE0A84C, W_LINK}, {0xFFD27A, 0xDE9F3C, W_TRUNK}, {0xFFBE55, 0xDB8A24, W_MOTORWAY}, {0xE0691A, 0xFFF9EE, W_TRAIL}}};
const Palette &pal(bool night) { return night ? NIGHT : DAY; }

float width(const Style &s, float z)
{
    const float t = (z - 10) / 2;
    if (t <= 0) return s.w[0];
    if (t >= 4) return s.w[4] * (1 + (t - 4) * 0.8f);
    const int i = (int)t;
    const float f = t - (float)i;
    if (s.w[i] == 0 && f < 0.5f) return 0;   // a kind of road comes in at its zoom, it doesn't creep in
    return s.w[i] + (s.w[i + 1] - s.w[i]) * f;
}
uint32_t area_color(const Palette &p, uint8_t cls)
{
    switch (cls) {
        case A_INDUSTRIAL: return p.industry;
        case A_COMMERCIAL: return p.shops;
        case A_CAMPUS: return p.campus;
        case A_HOSPITAL: return p.hospital;
        case A_AIRPORT: return p.airport;
        case A_CEMETERY: return p.cemetery;
        case A_GRASS: return p.grass;
        case A_PARK: return p.park;
        case A_FOREST: return p.forest;
        case A_PITCH: return p.pitch;
        case A_WATER: return p.water;
        case A_APRON: return p.apron;
        case A_BUILDING: return p.building;
        default: return p.land;
    }
}
float name_zoom(uint8_t cls)   // a street's name shows from here
{
    switch (cls) {
        case L_MOTORWAY: case L_TRUNK: return 11.4f;
        case L_PRIMARY: return 13.4f;
        case L_SECONDARY: return 14.2f;
        case L_TERTIARY: case L_TRAIL: return 15;
        case L_MINOR: return 15.6f;
        case L_RIVER: return 13;
        case L_SERVICE: case L_PATH: return 17;
        default: return 99;
    }
}
inline void blend(Color &p, Color k, int t) { if (t >= 32) p = k; else if (t > 0) p = mix(p, k, t); }
}  // namespace

Look look(bool night) { const Palette &p = pal(night); return {hex(p.land), hex(p.text), hex(p.glow)}; }

// ---------------------------------------------------------------- lines: each pixel by how far it is from the line
void stroke(Canvas &c, P a, P b, float width, Color k, bool caps, float strength)
{
    float r = width * 0.5f;
    if (r < 0.5f) strength *= r * 2, r = 0.5f;   // thinner than a pixel: fainter
    const float R = r + 0.5f;
    const float lox = std::min(a.x, b.x) - R, hix = std::max(a.x, b.x) + R, loy = std::min(a.y, b.y) - R, hiy = std::max(a.y, b.y) + R;
    if (hix <= (float)c.x0 || lox >= (float)c.x1 || hiy <= (float)c.y0 || loy >= (float)c.y1) return;
    const float dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
    if (len < 0.01f) { if (caps) disc(c, a.x, a.y, r, k); return; }
    const float ux = dx / len, uy = dy / len;
    const int full = (int)(32 * strength + 0.5f);
    const int y0 = std::max(c.y0, (int)floorf(loy)), y1 = std::min(c.y1, (int)ceilf(hiy));
    for (int y = y0; y < y1; y++) {
        const float py = (float)y + 0.5f - a.y;
        // the part of the row near the endless line, and the part surely inside this piece of it
        float xl = lox, xr = hix, sl = 1, sr = 0;
        if (fabsf(uy) > 1e-4f) {
            const float m = py * ux / uy, q = R / fabsf(uy);
            xl = std::max(xl, a.x + m - q), xr = std::min(xr, a.x + m + q);
            if (r > 1) { const float i = (r - 0.5f) / fabsf(uy); sl = a.x + m - i, sr = a.x + m + i; }
        } else if (r > 1 && fabsf(py) < r - 0.5f) sl = lox, sr = hix;
        if (sr > sl) {
            if (fabsf(ux) > 1e-4f) {
                float p = (0 - py * uy) / ux, q = (len - py * uy) / ux;
                if (p > q) std::swap(p, q);
                sl = std::max(sl, a.x + p), sr = std::min(sr, a.x + q);
            } else if (py * uy < 0 || py * uy > len) sr = sl;
        }
        int x0 = std::max(c.x0, (int)floorf(xl)), x1 = std::min(c.x1, (int)ceilf(xr));
        int s0 = std::max(x0, (int)ceilf(sl - 0.5f)), s1 = std::min(x1, (int)floorf(sr + 0.5f));
        Color *row = c.px + y * c.w;
        for (int x = x0; x < x1; x++) {
            if (x == s0 && s1 > s0) {
                if (full >= 32) std::fill(row + s0, row + s1, k); else for (int i = s0; i < s1; i++) row[i] = mix(row[i], k, full);
                x = s1;
                if (x >= x1) break;
            }
            const float px = (float)x + 0.5f - a.x, t = px * ux + py * uy;
            float d = fabsf(px * uy - py * ux);
            if (t < 0 || t > len) {
                if (!caps) { const float o = t < 0 ? -t : t - len; if (o > 0.5f) continue; }
                else { const float o = t < 0 ? t : t - len; d = sqrtf(d * d + o * o); }
            }
            const float v = R - d;
            if (v > 0) blend(row[x], k, v >= 1 ? full : (int)(v * (float)full + 0.5f));
        }
    }
}
void disc(Canvas &c, float cx, float cy, float r, Color k)
{
    const float R = r + 0.5f;
    for (int y = std::max(c.y0, (int)floorf(cy - R)); y < std::min(c.y1, (int)ceilf(cy + R)); y++)
        for (int x = std::max(c.x0, (int)floorf(cx - R)); x < std::min(c.x1, (int)ceilf(cx + R)); x++) {
            const float dx = (float)x + 0.5f - cx, dy = (float)y + 0.5f - cy, v = R - sqrtf(dx * dx + dy * dy);
            if (v > 0) blend(c.px[y * c.w + x], k, v >= 1 ? 32 : (int)(v * 32));
        }
}

Painter::Painter() { ink = (Color *)port::big_alloc(LABEL_W * LABEL_H * 2), alpha = (uint8_t *)port::big_alloc(LABEL_W * LABEL_H * 2); }
Painter::~Painter() { port::big_free(ink), port::big_free(alpha); }

void Painter::set(const Tile &t)
{
    const double span = exp2(32.0 - t.t);
    ox = (float)((t.tx * span - left) * k), oy = (float)((t.ty * span - top) * k), tk = (float)(span / TILE_UNITS * k);
}

// ---------------------------------------------------------------- areas: four lines to a row, their ends to a fraction of a pixel
void Painter::area(const Feature &f)
{
    if (f.cls == A_BUILDING && v.z < 15.5f) return;
    edges.clear();
    const int top4 = c.y0 * 4, end4 = c.y1 * 4;
    auto edge = [&](P a, P b) {
        a.y *= 4, b.y *= 4;
        if (a.y > b.y) std::swap(a, b);
        const int y0 = std::max(top4, (int)ceilf(a.y - 0.5f)), y1 = std::min(end4, (int)ceilf(b.y - 0.5f));
        if (y0 >= y1) return;
        const float d = (b.x - a.x) / (b.y - a.y);
        edges.push_back({a.x + ((float)y0 + 0.5f - a.y) * d, d, y0, y1});
    };
    Points p(f.body, f.end);
    const int rings = (int)p.count();
    for (int r = 0; r < rings && p.p < p.end; r++) {
        const int n = (int)p.count();
        p.x = p.y = 0;
        P first = {}, was = {};
        for (int i = 0; i < n && p.p < p.end; i++) {
            p.next();
            const P q = at(p.x, p.y);
            if (i) edge(was, q); else first = q;
            was = q;
        }
        if (n > 2) edge(was, first);
    }
    if (edges.empty()) return;
    std::sort(edges.begin(), edges.end(), [](const Edge &a, const Edge &b) { return a.y0 < b.y0; });
    const Color col = hex(area_color(pal(night), f.cls));
    active.clear();
    size_t next = 0;
    const float lo = (float)c.x0, hi = (float)c.x1;
    for (int y = edges[0].y0 / 4; y < c.y1 && (next < edges.size() || !active.empty()); y++) {
        int first = c.x1, last = c.x0 - 1;
        for (int s = y * 4; s < y * 4 + 4; s++) {
            while (next < edges.size() && edges[next].y0 <= s) active.push_back((int)next++);
            size_t m = 0;
            xs.clear();
            for (int i : active) { const Edge &e = edges[(size_t)i]; if (e.y1 > s) active[m++] = i, xs.push_back(e.x + (float)(s - e.y0) * e.dx); }
            active.resize(m);
            std::sort(xs.begin(), xs.end());
            for (size_t i = 0; i + 1 < xs.size(); i += 2) {
                const float a = std::max(lo, xs[i]), b = std::min(hi, xs[i + 1]);
                if (b <= a) continue;
                const int ia = (int)a, ib = (int)b;
                first = std::min(first, ia), last = std::max(last, std::min(ib, c.x1 - 1));
                if (ia == ib) { cover[(size_t)ia] = (int16_t)(cover[(size_t)ia] + (int)((b - a) * 16)); continue; }
                cover[(size_t)ia] = (int16_t)(cover[(size_t)ia] + (int)(((float)(ia + 1) - a) * 16));
                step[(size_t)ia + 1] += 16, step[(size_t)ib] -= 16;
                cover[(size_t)ib] = (int16_t)(cover[(size_t)ib] + (int)((b - (float)ib) * 16));
            }
        }
        if (last < first) continue;
        int run = 0;
        Color *row = c.px + y * c.w;
        for (int x = first; x <= last; x++) {
            run += step[(size_t)x];
            const int q = run + cover[(size_t)x];
            if (q >= 62) row[x] = col; else if (q > 1) row[x] = mix(row[x], col, q / 2);
        }
        std::fill(cover.begin() + first, cover.begin() + last + 2, 0), std::fill(step.begin() + first, step.begin() + last + 2, 0);
    }
}

// ---------------------------------------------------------------- roads, water, rails
void Painter::path(const Feature &f, float w, Color col, float strength)
{
    Points p(f.body, f.end);
    const int n = (int)p.count();
    P a = {};
    for (int i = 0; i < n && p.p < p.end; i++) {
        p.next();
        const P b = at(p.x, p.y);
        if (i) stroke(c, a, b, w, col, w >= 1.8f, strength);
        a = b;
    }
}
void Painter::dashes(const Feature &f, float w, Color col)
{
    Points p(f.body, f.end);
    const int n = (int)p.count();
    const float on = w * 2.2f + 3, period = on + w * 1.6f + 2.6f;
    float phase = 0;
    P a = {};
    for (int i = 0; i < n && p.p < p.end; i++) {
        p.next();
        const P b = at(p.x, p.y);
        if (i) {
            const float dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
            const bool off = std::max(a.x, b.x) < (float)c.x0 - w || std::min(a.x, b.x) > (float)c.x1 + w || std::max(a.y, b.y) < (float)c.y0 - w || std::min(a.y, b.y) > (float)c.y1 + w;
            if (off || len < 0.01f) phase = fmodf(phase + len, period);
            else for (float t = 0; t < len;) {
                const float e = std::min(len, t + std::max(0.05f, phase < on ? on - phase : period - phase));
                if (phase < on) stroke(c, {a.x + dx * t / len, a.y + dy * t / len}, {a.x + dx * e / len, a.y + dy * e / len}, w, col, true);
                phase += e - t, t = e;
                if (phase >= period) phase -= period;
            }
        }
        a = b;
    }
}
// pass 1: water and the roads' edges; 2: the roads; 3: bridges, over all that
void Painter::line(const Feature &f, int pass)
{
    if (f.cls > L_TRAIL) return;
    const Style &s = pal(night).line[f.cls - L_STREAM];
    const float w = width(s, v.z);
    if (w <= 0) return;
    const Color fill = hex(s.fill), edge = hex(s.edge), land = hex(pal(night).land);
    if (f.cls == L_TRAIL) {
        if (pass == 1 && v.z >= 13.5f) path(f, w + 2.4f, edge, 0.8f);
        else if (pass == 2) dashes(f, w, fill);
        return;
    }
    const bool water = f.cls == L_RIVER || f.cls == L_STREAM, road = is_road(f.cls);
    const bool bridge = road && (f.fl & FL_BRIDGE) && v.z >= 15.5f, tunnel = road && (f.fl & FL_TUNNEL);
    const bool cased = road && w >= 2.2f && f.cls != L_PATH;
    const float cw = w < 5 ? 0.9f : 1.3f;
    const Color own = tunnel ? mix(fill, land, 18) : !cased && road && !night && s.fill == 0xFFFFFF ? edge : fill;   // white streets too thin for an edge would vanish
    if (pass == 3) { if (bridge) path(f, w + 2 * cw + 1, edge), path(f, w, own); return; }
    if (bridge) return;
    if (pass == 1) { if (water) path(f, w, own); else if (cased) path(f, w + 2 * cw, tunnel ? mix(edge, land, 16) : edge); return; }
    if (water) return;
    path(f, w, own);
}
void Painter::tile(const Tile &t, int pass)
{
    set(t);
    Walker w(t);
    Feature f;
    while (w.next(f)) {
        if (is_area(f.cls)) { if (!pass) area(f); }
        else if (is_line(f.cls)) { if (pass) line(f, pass); }
        else break;
    }
}

void Painter::paint(Color *px, int w, int h, const View &view, const Pack &pk, Tiles &ts)
{
    c.px = px, c.w = w, c.h = h, c.whole();
    v = view;
    need.clear(), marks.clear(), cand.clear(), placed.clear();
    std::fill(px, px + w * h, hex(pal(night).land));
    if (!pk.ok()) return;
    cover.assign((size_t)w + 4, 0), step.assign((size_t)w + 4, 0);
    k = scale_of(v.z), left = v.x - w * 0.5 / k, top = v.y - h * 0.5 / k;
    level = pk.level_for(v.z);
    const double span = exp2(32.0 - pk.lv[level].t);
    struct Job { const Tile *t; int x0, y0, x1, y1; };
    std::vector<Job> jobs;
    for (int ty = (int)floor(top / span); ty <= (int)floor((top + h / k) / span); ty++)
        for (int tx = (int)floor(left / span); tx <= (int)floor((left + w / k) / span); tx++) {
            if (!pk.has(level, tx, ty) || jobs.size() > 48) continue;
            Job j = {nullptr, (int)lround((tx * span - left) * k), (int)lround((ty * span - top) * k), (int)lround(((tx + 1) * span - left) * k), (int)lround(((ty + 1) * span - top) * k)};
            auto is = ts.find(level, tx, ty, &j.t);
            if (is == Tiles::GONE) {
                need.push_back({level, tx, ty});
                for (int li = level - 1; li >= 0 && is != Tiles::HERE; li--) {   // a coarser one stands in until it comes
                    const int sh = pk.lv[level].t - pk.lv[li].t;
                    if (pk.has(li, tx >> sh, ty >> sh)) is = ts.find(li, tx >> sh, ty >> sh, &j.t);
                }
            }
            if (is == Tiles::HERE) jobs.push_back(j);
        }
    auto far = [&](const Need &n) { return hypot((n.tx + 0.5) * span - v.x, (n.ty + 0.5) * span - v.y); };
    std::sort(need.begin(), need.end(), [&](const Need &a, const Need &b) { return far(a) < far(b); });
    for (int pass = 0; pass < 4; pass++)
        for (auto &j : jobs) { c.part(j.x0, j.y0, j.x1, j.y1); if (c.x1 > c.x0 && c.y1 > c.y0) tile(*j.t, pass); }
    c.whole();
    if (!labels || !ink || !alpha) return;
    for (auto &j : jobs) gather(*j.t, j.x0, j.y0, j.x1, j.y1);
    place();
}

// ---------------------------------------------------------------- names
void Painter::gather(const Tile &t, int x0, int y0, int x1, int y1)
{
    set(t);
    Walker w(t);
    Feature f;
    const float z = v.z;
    while (w.next(f)) {
        if (f.name < 0 || cand.size() > 260) continue;
        int len;
        const char *s = t.str(f.name, &len);
        if (len <= 0) continue;
        if (is_point(f.cls)) {
            const int rank = rank_of(f.fl);
            bool show = true;
            switch (f.cls) {
                case P_CITY: show = z < 15.5f; break;
                case P_TOWN: show = z >= (rank <= 2 ? 9.5f : 11.5f) && z < 16.5f; break;
                case P_SUBURB: show = z >= 12 && z < 16.5f; break;
                case P_NEIGHBOURHOOD: show = z >= 13.5f && z < 18; break;
                case P_AIRPORT: show = z >= 10.5f; break;
                case P_STATION: show = z >= 14.5f; break;
                case P_POI: show = z >= (rank <= 8 ? 15.2f : rank <= 11 ? 16.2f : 17.2f); break;
                case P_TRAIL: show = z >= (rank <= 4 ? 12 : rank <= 6 ? 13 : 14); break;
                case P_CAMP: show = z >= 12; break;
                default: break;
            }
            if (!show) continue;
            Points p(f.body, f.end);
            p.next();
            const P q = at(p.x, p.y);
            if (q.x < (float)x0 || q.x >= (float)x1 || q.y < (float)y0 || q.y >= (float)y1) continue;   // its own tile has it
            const bool mark = f.cls == P_TRAIL || f.cls == P_CAMP;
            cand.push_back({(float)rank + (f.cls == P_POI ? 3.0f : f.cls == P_CITY ? -2.0f : mark ? -3.0f : 0), f.cls, false, s, (uint8_t)len, q.x, q.y, 0, 0, mark ? varint(p.p, p.end) : 0});
        } else if (is_line(f.cls) && f.cls <= L_TRAIL && z >= name_zoom(f.cls)) {
            // along the longest stretch that's nearly straight
            Points p(f.body, f.end);
            const int n = (int)p.count();
            P a = {}, from = {}, b0 = {}, b1 = {};
            float best = 0, dirx = 0, diry = 0;
            for (int i = 0; i < n && p.p < p.end; i++) {
                p.next();
                const P b = at(p.x, p.y);
                if (i) {
                    const float dx = b.x - a.x, dy = b.y - a.y, l = sqrtf(dx * dx + dy * dy);
                    if (l > 0.01f) {
                        const float ux = dx / l, uy = dy / l;
                        if (i == 1 || ux * dirx + uy * diry < 0.985f) from = a, dirx = ux, diry = uy;   // it bends: from here
                        const float mx = (from.x + b.x) / 2, my = (from.y + b.y) / 2, q = hypotf(b.x - from.x, b.y - from.y);
                        if (q > best && mx >= (float)x0 && mx < (float)x1 && my >= (float)y0 && my < (float)y1) best = q, b0 = from, b1 = b;
                    }
                }
                a = b;
            }
            if (best < 30) continue;
            float ang = atan2f(b1.y - b0.y, b1.x - b0.x);
            if (ang > (float)PI / 2) ang -= (float)PI;
            if (ang < -(float)PI / 2) ang += (float)PI;
            static const float RANK[] = {14, 6, 99, 13, 12, 10, 99, 99, 8.5f, 7, 5, 99, 2, 1, 9};
            const float r = RANK[f.cls - L_STREAM];
            if (r < 90) cand.push_back({r, f.cls, true, s, (uint8_t)len, (b0.x + b1.x) / 2, (b0.y + b1.y) / 2, ang, best, 0});
        }
    }
}
bool Painter::clash(int x0, int y0, int x1, int y1, const Cand &q, float same) const
{
    for (auto &b : placed) {
        if (x0 < b.x1 && x1 > b.x0 && y0 < b.y1 && y1 > b.y0) return true;
        if (b.n == q.n && !memcmp(b.s, q.s, q.n) && hypotf(b.cx - q.x, b.cy - q.y) < same) return true;
    }
    return false;
}
// The letters flat into `ink`, then what covers each pixel: alpha[0..] the letters, alpha[LABEL_W * LABEL_H..] the glow, 0..32.
bool Painter::make(const std::string &s, const Font &f, int track)
{
    std::string t = s;
    lw = text_w(t, f) + 5 + track * (int)t.size(), lh = std::min(f.h + 3, LABEL_H);
    if (lw > LABEL_W) return false;
    for (int y = 0; y < lh; y++) memset(ink + y * LABEL_W, 0, (size_t)lw * 2);
    Gfx g(ink, LABEL_W, LABEL_H);
    if (!track) g.text(2, 1, t, f, 0xFFFF);
    else { int x = 2; for (const char *p = t.c_str(); *p;) { const char *q = p; utf8_next(p); x += g.text(x, 1, std::string(q, p), f, 0xFFFF) + track; } }
    uint8_t *glow = alpha + LABEL_W * LABEL_H;
    auto in = [&](int x, int y) { return x < 0 || y < 0 || x >= lw || y >= lh ? 0 : (int)(ink[y * LABEL_W + x] >> 11); };
    for (int y = 0; y < lh; y++)
        for (int x = 0; x < lw; x++) {
            const int m = in(x, y), e = std::max(std::max(in(x - 1, y), in(x + 1, y)), std::max(in(x, y - 1), in(x, y + 1)));
            const int o = std::max(std::max(in(x - 1, y - 1), in(x + 1, y - 1)), std::max(in(x - 1, y + 1), in(x + 1, y + 1)));
            const int far = std::max(std::max(in(x - 2, y), in(x + 2, y)), std::max(in(x, y - 2), in(x, y + 2)));
            alpha[y * LABEL_W + x] = (uint8_t)(m + (m >> 4));
            const int q = std::max(std::max(m, e), std::max(o * 27 / 32, far * 14 / 32));
            glow[y * LABEL_W + x] = (uint8_t)(q + (q >> 4));
        }
    return true;
}
void Painter::put(float cx, float cy, float ang, Color text, Color gl)
{
    const uint8_t *glow = alpha + LABEL_W * LABEL_H;
    if (fabsf(ang) < 0.02f) {
        const int x0 = (int)lroundf(cx - (float)lw / 2), y0 = (int)lroundf(cy - (float)lh / 2);
        for (int y = std::max(0, -y0); y < lh && y0 + y < c.h; y++)
            for (int x = std::max(0, -x0); x < lw && x0 + x < c.w; x++) {
                Color &p = c.px[(y0 + y) * c.w + x0 + x];
                const int i = y * LABEL_W + x;
                if (glow[i]) blend(p, gl, glow[i]);
                if (alpha[i]) blend(p, text, alpha[i]);
            }
        return;
    }
    const float ca = cosf(ang), sa = sinf(ang), ex = (fabsf(ca) * (float)lw + fabsf(sa) * (float)lh) / 2 + 1, ey = (fabsf(sa) * (float)lw + fabsf(ca) * (float)lh) / 2 + 1;
    const int x0 = std::max(0, (int)(cx - ex)), x1 = std::min(c.w, (int)(cx + ex) + 1), y0 = std::max(0, (int)(cy - ey)), y1 = std::min(c.h, (int)(cy + ey) + 1);
    const int ux = (int)(ca * 256), uy = (int)(-sa * 256);
    for (int y = y0; y < y1; y++) {
        const float fx = (float)x0 + 0.5f - cx, fy = (float)y + 0.5f - cy;
        int u = (int)((ca * fx + sa * fy + (float)lw / 2 - 0.5f) * 256), w = (int)((-sa * fx + ca * fy + (float)lh / 2 - 0.5f) * 256);
        for (int x = x0; x < x1; x++, u += ux, w += uy) {
            const int iu = u >> 8, iw = w >> 8;
            if (iu < 0 || iw < 0 || iu >= lw - 1 || iw >= lh - 1) continue;
            const int fu = u & 255, fw = w & 255, i = iw * LABEL_W + iu;
            const auto s = [&](const uint8_t *m) { return ((m[i] * (256 - fu) + m[i + 1] * fu) * (256 - fw) + (m[i + LABEL_W] * (256 - fu) + m[i + LABEL_W + 1] * fu) * fw + 32768) >> 16; };
            const int a = s(glow);
            if (!a) continue;
            Color &p = c.px[y * c.w + x];
            blend(p, gl, a), blend(p, text, s(alpha));
        }
    }
}
void Painter::marker(const Cand &q)
{
    if (q.x < 8 || q.y < 8 || q.x > (float)c.w - 8 || q.y > (float)c.h - 8 || marks.size() >= 40) return;
    for (auto &m : marks) if (fabsf((float)m.x - q.x) < 17 && fabsf((float)m.y - q.y) < 17) return;
    const bool camp = q.cls == P_CAMP;
    const Color own = hex(camp ? 0xF07A34 : 0x2FA85C);
    disc(c, q.x, q.y + 1, 10, mix(0, own, 8)), disc(c, q.x, q.y, 9.6f, 0xFFFF), disc(c, q.x, q.y, 8.2f, own);
    Gfx g(c.px, c.w, c.h);
    g.icon((int)q.x - 8, (int)q.y - 8, camp ? I_TENT : I_TRAIL, 0xFFFF);
    marks.push_back({(int16_t)q.x, (int16_t)q.y, q.cls, q.id});
    placed.push_back({(int)q.x - 11, (int)q.y - 11, (int)q.x + 11, (int)q.y + 11, q.s, q.n, q.x, q.y});
    if (v.z < 13.5f || !make(latin(q.s, q.n), F10, 0)) return;
    float cx = q.x + 12 + (float)lw / 2;
    if (cx + (float)lw / 2 > (float)c.w) cx = q.x - 12 - (float)lw / 2;
    const int x0 = (int)(cx - (float)lw / 2), y0 = (int)(q.y - (float)lh / 2);
    Cand own_name = q;
    own_name.n = 0;   // its marker has the same name and is right here
    if (x0 < 0 || x0 + lw > c.w || clash(x0, y0, x0 + lw, y0 + lh, own_name, 0)) return;
    put(cx, q.y, 0, hex(camp ? pal(night).text : pal(night).park_text), hex(pal(night).glow));
    placed.push_back({x0, y0, x0 + lw, y0 + lh, q.s, 0, q.x, q.y});
}
void Painter::place()
{
    const Palette &p = pal(night);
    std::stable_sort(cand.begin(), cand.end(), [](const Cand &a, const Cand &b) { return a.rank < b.rank; });
    for (auto &q : cand) {
        if (placed.size() >= 90) break;
        if (q.cls == P_TRAIL || q.cls == P_CAMP) { marker(q); continue; }
        std::string s = latin(q.s, q.n);
        const Font *f = &F10;
        uint32_t col = p.quiet, dot = 0;
        int track = 0;
        switch (q.cls) {
            case P_CITY: f = &F16, col = p.text; break;
            case P_TOWN: f = &F12B, col = p.text; break;
            case P_SUBURB: case P_NEIGHBOURHOOD: col = p.hood, track = 1; for (auto &ch : s) if (ch >= 'a' && ch <= 'z') ch = (char)(ch - 32); break;
            case P_STATION: dot = p.rail_dot; break;
            case P_POI: dot = p.dot; break;
            case P_PARK: case L_TRAIL: col = p.park_text; break;
            case P_WATER: case L_RIVER: case L_STREAM: col = p.water_text; break;
            case L_MOTORWAY: case L_TRUNK: col = p.main_text; break;
            default: break;
        }
        if (!make(s, *f, track)) continue;
        float cx = q.x;
        float hw = (float)lw / 2, hh = (float)lh / 2 - 1;
        if (q.along) {
            if ((float)lw + 6 > q.room) continue;
            const float ca = fabsf(cosf(q.ang)), sa = fabsf(sinf(q.ang));
            hw = (ca * (float)lw + sa * (float)lh) / 2, hh = (sa * (float)lw + ca * (float)lh) / 2 - 1;
        } else if (dot) { cx = q.x + 5 + hw; if (cx + hw > (float)c.w - 1) cx = q.x - 5 - hw; }
        const int x0 = (int)(cx - hw) - (dot ? 7 : 0), x1 = (int)(cx + hw) + (dot ? 7 : 0), y0 = (int)(q.y - hh), y1 = (int)(q.y + hh);
        if (x0 < 1 || y0 < 1 || x1 > c.w - 1 || y1 > c.h - 1 || clash(x0 - 3, y0 - 1, x1 + 3, y1 + 1, q, q.along ? 190 : 120)) continue;
        if (dot) disc(c, q.x, q.y, 3.6f, hex(p.glow)), disc(c, q.x, q.y, 2.6f, hex(dot));
        put(cx, q.y, q.along ? q.ang : 0, hex(col), hex(p.glow));
        placed.push_back({x0 - 3, y0 - 1, x1 + 3, y1 + 1, q.s, q.n, q.x, q.y});
    }
}

void Painter::names(const Pack &pk, Tiles &ts, std::string *street, std::string *area_name)
{
    street->clear(), area_name->clear();
    if (!pk.ok()) return;
    const float mx = (float)c.w / 2, my = (float)c.h / 2;
    for (int li = level; li >= 0; li--) {
        const double span = exp2(32.0 - pk.lv[li].t);
        const int tx = (int)floor(v.x / span), ty = (int)floor(v.y / span);
        const Tile *t;
        if (!pk.has(li, tx, ty) || ts.find(li, tx, ty, &t) != Tiles::HERE) continue;
        set(*t);
        Walker w(*t);
        Feature f;
        float best = 34;
        while (w.next(f)) {
            if (!is_road(f.cls) || f.name < 0) continue;
            Points p(f.body, f.end);
            const int n = (int)p.count();
            P a = {};
            for (int i = 0; i < n && p.p < p.end; i++) {
                p.next();
                const P b = at(p.x, p.y);
                if (i) {
                    const float dx = b.x - a.x, dy = b.y - a.y, l2 = dx * dx + dy * dy;
                    float u = l2 > 0 ? ((mx - a.x) * dx + (my - a.y) * dy) / l2 : 0;
                    u = u < 0 ? 0 : u > 1 ? 1 : u;
                    const float d = hypotf(a.x + u * dx - mx, a.y + u * dy - my);
                    if (d < best) { best = d; int len; const char *s = t->str(f.name, &len); *street = latin(s, (size_t)len); }
                }
                a = b;
            }
        }
        break;
    }
    // the nearest name of an area, from the finest tiles here that have one
    double bd = 1e30;
    for (int li = pk.nlv - 1; li >= 0 && area_name->empty(); li--) {
        const double span = exp2(32.0 - pk.lv[li].t);
        const int cx = (int)floor(v.x / span), cy = (int)floor(v.y / span);
        for (int ty = cy - 1; ty <= cy + 1; ty++)
            for (int tx = cx - 1; tx <= cx + 1; tx++) {
                const Tile *t;
                if (!pk.has(li, tx, ty) || ts.find(li, tx, ty, &t) != Tiles::HERE) continue;
                Walker w(*t);
                Feature f;
                while (w.next(f)) {
                    if ((f.cls != P_NEIGHBOURHOOD && f.cls != P_SUBURB && f.cls != P_TOWN) || f.name < 0) continue;
                    Points p(f.body, f.end);
                    p.next();
                    const double d = hypot((tx + p.x / 4096.0) * span - v.x, (ty + p.y / 4096.0) * span - v.y) * (f.cls == P_NEIGHBOURHOOD ? 1 : f.cls == P_SUBURB ? 1.5 : 2.5);
                    if (d < bd) { bd = d; int len; const char *s = t->str(f.name, &len); *area_name = latin(s, (size_t)len); }
                }
            }
    }
}
}  // namespace maps
