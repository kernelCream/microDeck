// The look, in one place: every window, both screens. Apps have colours; what you press is calm until it's selected.
#pragma once
#include "gfx.h"

struct Theme {
    bool dark;
    Color bg;        // a window
    Color panel;     // the bar at the top, title bars, toolbars
    Color card;      // a control or a raised row
    Color press;     // while a finger is on it
    Color line;      // hairlines
    Color text, dim, faint;
    Color accent, on_accent;
    Color sel;       // the selected row (the accent, faintly)
    Color good, warn, bad;
};
extern Theme th;

struct Accent { const char *name; uint32_t dark, light; };
extern const Accent ACCENTS[];
extern const int ACCENT_N;
void theme_set(bool dark, int accent);
Theme theme_as(bool dark);   // the other one, for what lies on a picture of its own (maps)
constexpr int RAD = 6;       // the corners of everything
constexpr int TOUCH = 34;    // the height of a row a finger can hit
