// What the CYD shows: the document laid out and turned into a display list (wr.h), the cursor,
// and the way back from a touch to a place in the text.
#pragma once
#include "doc.h"
#include <vector>
#include <stdint.h>

struct Mark { int p, a, b; };               // a stretch of a paragraph to light up (find results)

struct View {
    bool web = true;                        // web layout (text wraps at the screen) or print layout
    int zoom = 75;                          // percent (100 % = 96 dpi, as in Writer)
    uint8_t fit = 0;                        // print layout: 0 the zoom, 1 page width, 2 whole page
    bool marks = false;                     // formatting marks
    bool ruler = true;
    bool bounds = true;                     // text boundaries
    float sy = 0, sx = 0;                   // scrolled, screen pixels
    // set by build()
    float z = 0.05f;                        // pixels per twip
    int top = 0;                            // the first row below the ruler
    struct Vis { int p, l, y0, y1; float ox; };   // lines on screen: their rows and where x 0 is
    std::vector<Vis> vis;
    float doc_h = 0;                        // the whole height in pixels
    int cur_x = 0, cur_y = 0, cur_h = 0;    // the cursor, on screen
    int cur_page = 0;                       // the page the cursor is on
    int first_page = 0;                     // the page at the top of the screen
};

struct Extras {
    const std::vector<Mark> *finds = nullptr;
    bool (*misspelled)(const char *w, int n) = nullptr;   // spelling, on the words on screen
    Pos skip_word = Pos{-1, 0};             // not this one (being typed)
};

const int VIEW_W = 316;                     // the scroll bar takes the right edge
void view_layout(Doc &d, View &v);          // the layout for this view, and the zoom it needs
void view_build(Doc &d, View &v, std::vector<uint8_t> &out, const Extras &ex);
void view_cursor(const Doc &d, View &v);    // cur_x / cur_y / cur_h
void view_follow(Doc &d, View &v, int margin = 24);   // scrolls so the cursor shows
bool view_hit(const Doc &d, const View &v, int x, int y, Pos *out);
float view_page_px(const Doc &d, const View &v, int page);   // the top of a page, unscrolled
void view_clamp(View &v);
// moving by lines on screen: the position one line up/down from p, at the screen column x
bool view_line_move(const Doc &d, const View &v, Pos p, int dir, float want_x, Pos *out);
float view_x_of(const Doc &d, const View &v, Pos p);     // the cursor's x for p, in twips within its box
int view_zoom_fit(const Doc &d, int fit);   // the percent that fits the page width / the whole page
float view_para_y(const Doc &d, const View &v, int p);   // where a paragraph starts, unscrolled pixels from the top
