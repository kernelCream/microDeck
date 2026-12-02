// Laying out the document: lines (word wrap, alignment, justification, tabs, indents, lists),
// then the pages (spacing, page breaks, widows and orphans, keep with next, table rows, header and
// footer). Print layout uses the real page; web layout wraps the text at a given width.
// The Liberation fonts' advance widths, so it lays out the way the PDF and the CYD draw it.
#pragma once
#include "doc.h"

namespace lay {
const int LIST_STEP = 360;      // 0.635 cm a list level
const int TAB_STEP = 709;       // default tab stops every 1.25 cm
const int CELL_PAD = 57;        // a table cell's padding, 0.1 cm
const int WEB_BREAK = 300;      // web layout: the room a page break takes

void run(Doc &d, bool web, int wrap);          // up to date (only what changed)
extern float obj_z;                             // pixels per twip, for the pictures' sizes (the view sets it)
float obj_w(const Para &q, int off);           // a picture's width in twips (0: none there)
// measuring
float char_w(const CharFmt &f, uint8_t c);      // twips
int font_px_size(const CharFmt &f);             // the em size in twips, super/subscript applied
int raise_of(const CharFmt &f);                 // twips up (super) or down (negative)
void font_metrics(const CharFmt &f, int *asc, int *desc);
float advance(const ParaFmt &pf, uint8_t c, const CharFmt &f, float x);   // tabs too; x: where it starts
// within a laid-out paragraph
int line_of(const Para &q, int off, bool at_end_prefers_prev = true);
float x_of(const Doc &d, const Para &q, const Line &ln, int off);   // twips from the paragraph box's left
int off_at(const Doc &d, const Para &q, const Line &ln, float x);
int list_indent(const ParaFmt &pf);             // where the text of a list item starts
std::string list_label(const ParaFmt &pf, int num);
}
