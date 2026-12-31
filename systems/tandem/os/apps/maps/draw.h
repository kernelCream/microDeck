// Maps: drawing. A picture of the map bigger than the window is made in the background and moved about under it, so a finger
// never waits for a street. Everything is antialiased, straight into 16-bit pixels.
#pragma once
#include "gfx.h"
#include "pack.h"

namespace maps {

struct View { double x = 0, y = 0; float z = 12; };   // the centre in world units, the zoom
struct Mark { int16_t x, y; uint8_t cls; uint32_t id; };   // a trail's start or a camp, where it is in the picture

struct Canvas {
    Color *px = nullptr;
    int w = 0, h = 0, x0 = 0, y0 = 0, x1 = 0, y1 = 0;   // the part being drawn
    void whole() { x0 = y0 = 0, x1 = w, y1 = h; }
    void part(int a, int b, int c, int d) { x0 = std::max(0, a), y0 = std::max(0, b), x1 = std::min(w, c), y1 = std::min(h, d); }
};
struct P { float x, y; };
void stroke(Canvas &c, P a, P b, float width, Color k, bool caps = true, float strength = 1);
void disc(Canvas &c, float x, float y, float r, Color k);

class Painter {
public:
    Painter();
    ~Painter();
    bool night = true, labels = true;
    std::vector<Mark> marks;                  // after paint()
    struct Need { int li, tx, ty; };
    std::vector<Need> need;                   // after paint(): the tiles that weren't there, nearest the centre first
    void paint(Color *px, int w, int h, const View &v, const Pack &pk, Tiles &ts);
    // the street nearest the middle of the last picture, and the neighbourhood or town it's in
    void names(const Pack &pk, Tiles &ts, std::string *street, std::string *area);

private:
    struct Edge { float x, dx; int y0, y1; };   // in quarter rows
    struct Cand { float rank; uint8_t cls; bool along; const char *s; uint8_t n; float x, y, ang, room; uint32_t id; };
    struct Box { int x0, y0, x1, y1; const char *s; uint8_t n; float cx, cy; };
    Canvas c;
    View v;
    int level = 0;
    double k = 1, left = 0, top = 0;          // pixels in a unit; the picture's corner
    float ox = 0, oy = 0, tk = 1;             // a tile's units to pixels
    std::vector<Edge> edges;
    std::vector<int> active;
    std::vector<float> xs;
    std::vector<int16_t> cover, step;
    std::vector<Cand> cand;
    std::vector<Box> placed;
    Color *ink = nullptr;                     // a label, flat: its letters and the glow round them
    uint8_t *alpha = nullptr;
    int lw = 0, lh = 0;

    P at(int32_t x, int32_t y) const { return {ox + (float)x * tk, oy + (float)y * tk}; }
    void set(const Tile &t);
    void tile(const Tile &t, int pass);
    void area(const Feature &f);
    void line(const Feature &f, int pass);
    void path(const Feature &f, float w, Color k, float strength = 1);
    void dashes(const Feature &f, float w, Color k);
    void gather(const Tile &t, int x0, int y0, int x1, int y1);
    void place();
    void marker(const Cand &q);
    bool make(const std::string &s, const Font &f, int track);
    void put(float x, float y, float ang, Color text, Color glow);
    bool clash(int x0, int y0, int x1, int y1, const Cand &q, float same) const;
};

struct Look { Color land, text, glow; };
Look look(bool night);
}  // namespace maps
