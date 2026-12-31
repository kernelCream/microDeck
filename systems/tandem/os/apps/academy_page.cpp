// Drawing a lesson (academy/page.h).
#include "academy/page.h"
#include "port.h"
#include <algorithm>
#include <stdlib.h>

namespace academy {
Image::~Image() { port::big_free(px); }

// ---------------------------------------------------------------- the pictures
ImageP Shelf::get(const Picture &p, bool want)
{
    std::lock_guard<std::mutex> lk(mx);
    for (auto i = have.begin(); i != have.end(); ++i)
        if ((*i)->id == p.id && (*i)->w == p.w) { have.splice(have.begin(), have, i); return have.front(); }
    if (want && list.size() < 60 && std::none_of(list.begin(), list.end(), [&](const Picture &q) { return q.id == p.id && q.w == p.w; })) list.push_back(p);
    return nullptr;
}
void Shelf::put(const ImageP &i)
{
    std::lock_guard<std::mutex> lk(mx);
    const auto size = [](const ImageP &q) { return 64 + (!q->px ? 0 : q->mask ? (size_t)q->w * q->h / 2 : (size_t)q->w * q->h * 2); };
    have.push_front(i), held += size(i);
    list.erase(std::remove_if(list.begin(), list.end(), [&](const Picture &q) { return q.id == i->id && q.w == i->w; }), list.end());
    while (held > budget && have.size() > 1) held -= size(have.back()), have.pop_back();
}
bool Shelf::next(Picture *p) { std::lock_guard<std::mutex> lk(mx); if (list.empty()) return false; *p = list.front(); return true; }
void Shelf::forget_wanted() { std::lock_guard<std::mutex> lk(mx); list.clear(); }
void Shelf::clear() { std::lock_guard<std::mutex> lk(mx); have.clear(), list.clear(), held = 0; }

void draw_image(Gfx &g, int x, int y, const Image &i, Color ink, bool dark)
{
    if (!i.px) return;
    if (i.mask) { g.mask4(x, y, i.px, i.w, i.h, ink); return; }
    const Rect q = Rect{x, y, i.w, i.h}.meet(g.clip);
    for (int v = q.y; v < q.b(); v++) {
        const Color *s = (const Color *)i.px + (size_t)(v - y) * (size_t)i.w + (q.x - x);
        Color *o = g.px + v * g.stride + q.x;
        if (dark) for (int k = 0; k < q.w; k++) o[k] = mix(s[k], 0, 4);   // white paper glares beside a dark page
        else std::copy(s, s + q.w, o);
    }
}

// ---------------------------------------------------------------- the page
const std::vector<Frag> &Page::pieces(const Lesson &l, int block)
{
    if (of != &l) laid.clear(), of = &l;
    clock++;
    Laid *old = nullptr;
    for (auto &q : laid) { if (q.block == block) { q.used = clock; return q.f; } if (!old || q.used < old->used) old = &q; }
    if (laid.size() < 48) { laid.reserve(48); laid.push_back({}); old = &laid.back(); }
    old->block = block, old->used = clock, old->f.clear();
    l.lay(block, &old->f);
    return old->f;
}
static void words(Gfx &g, int x, int base, const char *s, int n, const book::Face &f, Color c)
{
    if (base + f.h < g.clip.y || base - f.h - 2 > g.clip.b()) return;
    for (int i = 0; i < n; i++) {
        const book::Letter &q = f.at((uint8_t)s[i]);
        if (q.w && x + q.x < g.clip.r() && x + q.x + q.w > g.clip.x) g.mask4(x + q.x, base + q.y, f.bits + q.off, q.w, q.h, c);
        x += q.adv;
    }
}
bool Page::draw(Gfx &g, const Lesson &l, Rect r, int top, const Look &k, Shelf &shelf, int mark)
{
    spots.clear(), shown.clear();
    if (!l.n) return true;
    const Rect clip = g.clip;
    g.clip = clip.meet(r);
    const Style &st = STYLES[l.size];
    const int W = l.width - 2 * MARGIN, x0 = r.x;
    bool all = true;
    for (int i = l.at_y(top); i < l.n && l.b[i].y < top + r.h; i++) {
        const Block &b = l.b[i];
        const int y = r.y + b.y - top;
        if (!b.h) continue;
        const std::vector<Frag> &f = pieces(l, i);
        // what's behind the words
        if (b.kind == QUOTE) g.round({x0 + MARGIN, y + 1, 3, b.h - st.gap - 2}, 1, k.line);
        else if (b.kind == CODE) {
            const int a = b.level & 1 ? y + (f.empty() ? 0 : std::max<int>(0, f[0].y - st.mono->asc - 6)) : y - 8, e = y + b.h - (b.level & 2 ? st.gap : -8);
            Rect box = {x0 + MARGIN - 2, a, W + 4, e - a};
            const Rect c2 = g.clip;
            g.clip = c2.meet({box.x, y, box.w, b.h});
            g.round(box, 6, k.card);
            g.clip = c2;
        } else if (b.kind == ROW) {
            const Table &t = l.tables[b.num];
            const int h = b.h - (i == t.first + t.rows - 1 ? st.gap + (t.cards ? 2 : 4) : 0);
            if (t.cards) g.round({x0 + MARGIN, y + 2, W, h - 4}, 6, k.card);
            else {
                if (b.level) g.fill({x0 + MARGIN, y, t.width, h}, k.card);
                g.hline(x0 + MARGIN, y + h - 1, t.width, k.line);
                if (i == t.first) g.hline(x0 + MARGIN, y, t.width, k.line);
            }
        } else if (b.kind == HEAD && b.level <= 2 && i > 1) g.hline(x0 + MARGIN, y + 5, W, k.line);
        if (!f.empty() && (b.kind == BULLET || b.kind == NUMBER)) {
            const int left = x0 + MARGIN + b.level * st.step, base = y + f[0].y;
            if (b.kind == NUMBER) { const std::string s = std::to_string(b.num) + "."; int w = 0; for (char c : s) w += st.text->at((uint8_t)c).adv; words(g, left + st.step - 1 - w, base, s.data(), (int)s.size(), *st.text, k.dim); }
            else if (b.level & 1) g.ring((float)left + 7, (float)base - st.text->asc * 0.4f, 2.4f, 1, k.dim);
            else g.circle((float)left + 7, (float)base - st.text->asc * 0.4f, 2.3f, k.dim);
        }
        for (const Frag &q : f) {
            const int x = x0 + q.x, base = y + q.y;
            if (q.link >= 0) {
                const Rect at = q.face ? Rect{x - 2, base - q.face->asc - 3, q.w + 4, q.face->asc + 8} : Rect{x, base + l.pics[(size_t)q.pic].depth - l.pics[(size_t)q.pic].h, q.w, l.pics[(size_t)q.pic].h};
                if (at.y < r.b() && at.b() > r.y) { spots.push_back({at, q.link, -1}); if (shown.empty() || shown.back() != q.link) shown.push_back(q.link); }
                if (q.link == mark) g.round(at, 4, k.sel);
            }
            if (!q.face) {
                const Picture &p = l.pics[(size_t)q.pic];
                const Rect at = {x, base + p.depth - p.h, p.w, p.h};
                if (at.y >= r.b() || at.b() <= r.y) continue;
                if (q.link < 0 && (p.small || !p.mask)) spots.push_back({at, -1, q.pic});
                if (const ImageP m = shelf.get(p)) {
                    if (m->px) draw_image(g, at.x, at.y, *m, q.link >= 0 ? k.link : q.flags & Frag::DIM ? k.dim : k.ink, k.dark);
                    else g.round(at, 4, k.card);
                } else { all = false; g.round(at, 4, k.card); }
                continue;
            }
            if (q.flags & Frag::CODE_BG) g.round({x - 1, base - q.face->asc - 2, q.w + 2, q.face->asc + 6}, 3, k.card);
            words(g, x, base, l.text + q.off, q.n, *q.face, q.link >= 0 ? k.link : q.flags & Frag::DIM ? k.dim : k.ink);
        }
    }
    g.clip = clip;
    return all;
}
}  // namespace academy
