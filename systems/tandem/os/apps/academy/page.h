// A lesson drawn: what's between two heights of it, straight into the window. The pictures come from a Shelf, which the
// app's reader fills: what isn't there yet is a pale box, and goes on the list of what's wanted.
#pragma once
#include "lesson.h"
#include "gfx.h"
#include <list>
#include <mutex>

namespace academy {
struct Image { uint32_t id = 0; int w = 0, h = 0; bool mask = false; uint8_t *px = nullptr; Image() = default; Image(const Image &) = delete; ~Image(); };   // px nullptr: it can't be read
using ImageP = std::shared_ptr<const Image>;

class Shelf {                    // pictures ready to draw, the ones used last; any thread
public:
    size_t budget = 900 * 1024;
    ImageP get(const Picture &p, bool want = true);     // nullptr: not here, but on the list now
    void put(const ImageP &i);
    bool next(Picture *p);       // the first on the list, for the reader
    void forget_wanted();
    void clear();
    size_t bytes() const { return held; }
private:
    mutable std::mutex mx;
    std::list<ImageP> have;      // the last used first
    std::vector<Picture> list;
    size_t held = 0;
};

struct Look { Color bg, ink, dim, link, sel, card, line; bool dark; };

struct Page {                    // one thread's: what it drew last, laid out
    struct Spot { Rect r; int link, pic; };
    std::vector<Spot> spots;     // links and pictures, where they were drawn
    std::vector<int> shown;      // the links on the screen, in order
    // The lesson from height `top` on, in r. mark: a link to show as chosen (-1). Returns whether all its pictures were there.
    bool draw(Gfx &g, const Lesson &l, Rect r, int top, const Look &k, Shelf &s, int mark);
    void forget() { laid.clear(); of = nullptr; }
    const std::vector<Frag> &pieces(const Lesson &l, int block);
private:
    struct Laid { int block; uint32_t used; std::vector<Frag> f; };
    std::vector<Laid> laid;
    const Lesson *of = nullptr;
    uint32_t clock = 0;
};
void draw_image(Gfx &g, int x, int y, const Image &i, Color ink, bool dark);
}  // namespace academy
