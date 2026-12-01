// TinyDeck Maps: drawing into an 8-bit frame (one palette index a pixel). The map is drawn whole into
// this frame and only then sent to the panel, so a frame never shows half drawn.
//   polygons (even-odd, any number of rings), thick lines with round joins, discs, 1-px lines
// Everything is clipped to the current clip rectangle (the tile being drawn, or the whole frame).
#pragma once
#include <stdint.h>
#include <string.h>
#include <math.h>
#include <algorithm>

namespace raster {

// (the ESP32's GCC 8 trips over fminf / fmaxf here: plain comparisons instead)
inline float fmn(float a, float b) { return a < b ? a : b; }
inline float fmx(float a, float b) { return a > b ? a : b; }

struct Frame {
    uint8_t *px = nullptr;
    int w = 0, h = 0;
    int cx0 = 0, cy0 = 0, cx1 = 0, cy1 = 0;   // clip: [cx0, cx1) x [cy0, cy1)
    void clip_all() { cx0 = 0, cy0 = 0, cx1 = w, cy1 = h; }
    void clip(int x0, int y0, int x1, int y1)
    {
        cx0 = x0 < 0 ? 0 : x0, cy0 = y0 < 0 ? 0 : y0;
        cx1 = x1 > w ? w : x1, cy1 = y1 > h ? h : y1;
    }
    void clear(uint8_t c) { memset(px, c, (size_t)w * h); }
    inline void span(int y, int x0, int x1, uint8_t c)   // [x0, x1) on row y, clipped
    {
        if (y < cy0 || y >= cy1) return;
        if (x0 < cx0) x0 = cx0;
        if (x1 > cx1) x1 = cx1;
        if (x1 > x0) memset(px + y * w + x0, c, x1 - x0);
    }
    inline void dot(int x, int y, uint8_t c)
    {
        if (x >= cx0 && x < cx1 && y >= cy0 && y < cy1) px[y * w + x] = c;
    }
    void rect(int x, int y, int rw, int rh, uint8_t c)
    {
        for (int j = y; j < y + rh; j++) span(j, x, x + rw, c);
    }
};

struct P { float x, y; };

// ---------------------------------------------------------------- polygons
// Edges are gathered for a band of rows at a time; if there are too many for the pool, the band is
// split in two (a huge lake costs a few more passes, never a crash).
struct Edge { float x, dx; int16_t y0, y1; };

class Filler {
public:
    static const int POOL = 1536;
    Edge edges[POOL];
    int n = 0;
    bool overflow = false;
    int ry0, ry1;   // the rows being gathered

    void begin(int y0, int y1) { n = 0, overflow = false, ry0 = y0, ry1 = y1; }
    void edge(P a, P b)
    {
        if (a.y == b.y) return;
        if (a.y > b.y) std::swap(a, b);
        int ys = (int)ceilf(a.y - 0.5f), ye = (int)ceilf(b.y - 0.5f);
        if (ys < ry0) ys = ry0;
        if (ye > ry1) ye = ry1;
        if (ys >= ye) return;
        if (n >= POOL) { overflow = true; return; }
        float dx = (b.x - a.x) / (b.y - a.y);
        Edge &e = edges[n++];
        e.x = a.x + (ys + 0.5f - a.y) * dx;
        e.dx = dx;
        e.y0 = (int16_t)ys;
        e.y1 = (int16_t)ye;
    }
    // fills what was gathered (even-odd)
    void fill(Frame &f, uint8_t c)
    {
        if (!n) return;
        std::sort(edges, edges + n, [](const Edge &a, const Edge &b) { return a.y0 < b.y0; });
        static int act[512];
        static float xs[512];
        int na = 0, next = 0;
        int y = edges[0].y0;
        while (y < ry1 && (next < n || na)) {
            while (next < n && edges[next].y0 <= y) {
                if (na < 512) act[na++] = next;
                next++;
            }
            int k = 0;
            for (int i = 0; i < na; i++) {
                Edge &e = edges[act[i]];
                if (e.y1 <= y) continue;
                act[k++] = act[i];
            }
            na = k;
            if (!na) {
                if (next >= n) break;
                y = edges[next].y0;
                continue;
            }
            for (int i = 0; i < na; i++) {
                Edge &e = edges[act[i]];
                xs[i] = e.x + (y - e.y0) * e.dx;
            }
            // insertion sort: the crossings come almost sorted
            for (int i = 1; i < na; i++) {
                float v = xs[i];
                int j = i - 1;
                while (j >= 0 && xs[j] > v) { xs[j + 1] = xs[j]; j--; }
                xs[j + 1] = v;
            }
            for (int i = 0; i + 1 < na; i += 2) f.span(y, (int)ceilf(xs[i] - 0.5f), (int)ceilf(xs[i + 1] - 0.5f), c);
            y++;
        }
    }
};

// ---------------------------------------------------------------- convex shapes
// a convex polygon of n <= 8 points
inline void fill_convex(Frame &f, const P *p, int n, uint8_t c)
{
    float ymin = p[0].y, ymax = p[0].y;
    for (int i = 1; i < n; i++) { ymin = fmn(ymin, p[i].y); ymax = fmx(ymax, p[i].y); }
    int ys = (int)ceilf(ymin - 0.5f), ye = (int)ceilf(ymax - 0.5f);
    if (ys < f.cy0) ys = f.cy0;
    if (ye > f.cy1) ye = f.cy1;
    for (int y = ys; y < ye; y++) {
        float yc = y + 0.5f, xl = 1e9f, xr = -1e9f;
        for (int i = 0; i < n; i++) {
            const P &a = p[i], &b = p[(i + 1) % n];
            if ((a.y <= yc && b.y > yc) || (b.y <= yc && a.y > yc)) {
                float x = a.x + (yc - a.y) * (b.x - a.x) / (b.y - a.y);
                xl = fmn(xl, x);
                xr = fmx(xr, x);
            }
        }
        if (xr > xl) f.span(y, (int)ceilf(xl - 0.5f), (int)ceilf(xr - 0.5f), c);
    }
}

inline void disc(Frame &f, float cx, float cy, float r, uint8_t c)
{
    if (r < 0.5f) return;
    int ys = (int)ceilf(cy - r - 0.5f), ye = (int)ceilf(cy + r - 0.5f);
    if (ys < f.cy0) ys = f.cy0;
    if (ye > f.cy1) ye = f.cy1;
    float r2 = r * r;
    for (int y = ys; y < ye; y++) {
        float dy = y + 0.5f - cy, d = r2 - dy * dy;
        if (d <= 0) continue;
        float hw = sqrtf(d);
        f.span(y, (int)ceilf(cx - hw - 0.5f), (int)ceilf(cx + hw - 0.5f), c);
    }
}

// a 1-px line (Bresenham), for the thinnest roads
inline void line1(Frame &f, float x0, float y0, float x1, float y1, uint8_t c)
{
    int ax = (int)floorf(x0), ay = (int)floorf(y0), bx = (int)floorf(x1), by = (int)floorf(y1);
    if ((ax < f.cx0 && bx < f.cx0) || (ax >= f.cx1 && bx >= f.cx1) || (ay < f.cy0 && by < f.cy0) || (ay >= f.cy1 && by >= f.cy1)) return;
    int dx = abs(bx - ax), sx = ax < bx ? 1 : -1, dy = -abs(by - ay), sy = ay < by ? 1 : -1, err = dx + dy;
    for (int k = 0; k < 4000; k++) {
        f.dot(ax, ay, c);
        if (ax == bx && ay == by) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; ax += sx; }
        if (e2 <= dx) { err += dx; ay += sy; }
    }
}

// a thick segment: a quad, with round ends when it is wide enough to show them
inline void segment(Frame &f, P a, P b, float w, uint8_t c, bool caps)
{
    float r = w * 0.5f;
    float minx = fmn(a.x, b.x) - r, maxx = fmx(a.x, b.x) + r, miny = fmn(a.y, b.y) - r, maxy = fmx(a.y, b.y) + r;
    if (maxx < f.cx0 || minx >= f.cx1 || maxy < f.cy0 || miny >= f.cy1) return;
    if (w < 1.15f) { line1(f, a.x, a.y, b.x, b.y, c); return; }
    float dx = b.x - a.x, dy = b.y - a.y, len = sqrtf(dx * dx + dy * dy);
    if (len < 0.01f) { if (caps) disc(f, a.x, a.y, r, c); return; }
    float nx = -dy / len * r, ny = dx / len * r;
    P q[4] = {{a.x + nx, a.y + ny}, {b.x + nx, b.y + ny}, {b.x - nx, b.y - ny}, {a.x - nx, a.y - ny}};
    fill_convex(f, q, 4, c);
    if (caps) disc(f, b.x, b.y, r, c);
}

}  // namespace raster
