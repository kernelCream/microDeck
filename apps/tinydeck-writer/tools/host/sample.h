// a document to look at on the PC
#pragma once
#include "doc.h"
#include <string.h>
static void sample_doc(Doc &d)
{
    d.clear();
    auto para = [&](int style, const char *t) {
        Para q; q.style = (uint8_t)style; q.t = t; q.runs.push_back({(uint16_t)q.t.size(), 0}); d.P.push_back(q);
    };
    d.P.clear();
    para(S_TITLE, "The Lighthouse Report");
    para(S_SUBTITLE, "Notes from a winter on the coast");
    para(S_H1, "1. Introduction");
    para(S_BODY, "This document was written on the TinyDeck with Writer. It has bold, italic and underlined words, a list, a table and page numbers, and it opens in LibreOffice just the same.");
    // some formatting in the body text
    {
        Para &q = d.P.back();
        CharAttr b; b.mask = CA_BOLD; b.bold = true;
        CharAttr i; i.mask = CA_ITALIC; i.italic = true;
        CharAttr u; u.mask = CA_UNDER; u.under = 1;
        d.cur = d.anchor = Pos{(int)d.P.size() - 1, 0};
        d.set_char(Pos{3, 41}, Pos{3, 45}, [&](CharAttr &c) { c.mask |= CA_BOLD; c.bold = true; });
        d.set_char(Pos{3, 47}, Pos{3, 53}, [&](CharAttr &c) { c.mask |= CA_ITALIC; c.italic = true; });
        d.set_char(Pos{3, 58}, Pos{3, 68}, [&](CharAttr &c) { c.mask |= CA_UNDER; c.under = 1; });
        (void)q; (void)b; (void)i; (void)u;
    }
    para(S_BODY, "The keeper climbs the tower each evening. The lamp must be lit before the sun is down, and the glass wiped clean of salt. Justified text spreads the words so both edges line up, the way a printed book does.");
    d.P.back().pa.mask |= PA_ALIGN; d.P.back().pa.align = AL_JUSTIFY;
    para(S_H2, "1.1 Things to bring");
    para(S_BODY, "Oil for the lamp");
    d.P.back().pa.mask |= PA_LIST; d.P.back().pa.list = LS_BULLET;
    para(S_BODY, "A warm coat and a good book");
    d.P.back().pa.mask |= PA_LIST; d.P.back().pa.list = LS_BULLET;
    para(S_BODY, "First, check the weather");
    d.P.back().pa.mask |= PA_LIST; d.P.back().pa.list = LS_NUMBER;
    para(S_BODY, "Then wind the clockwork");
    d.P.back().pa.mask |= PA_LIST; d.P.back().pa.list = LS_NUMBER;
    para(S_BODY, "Teh misspeled words get a red line.");
    para(S_BODY, "");
    d.cur = d.anchor = Pos{(int)d.P.size() - 1, 0};
    d.insert_table(3, 3);
    const char *cells[] = {"Day", "Wind", "Lamp", "Monday", "NW 5", "lit 16:42", "Tuesday", "W 7", "lit 16:40"};
    int s = d.table_start(d.cur.p);
    for (int k = 0; k < 9; k++) { d.P[s + k].t = cells[k]; d.P[s + k].runs.assign(1, Run{(uint16_t)strlen(cells[k]), 0}); }
    for (int k = 0; k < 3; k++) d.set_char(Pos{s + k, 0}, Pos{s + k, (int)strlen(cells[k])}, [](CharAttr &c) { c.mask |= CA_BOLD; c.bold = true; });
    for (int k = 0; k < 30; k++) para(S_BODY, "More text to fill the pages, so the page breaks and the page numbers in the footer can be seen. Lorem ipsum dolor sit amet.");
    d.page.footer = true;
    d.page.footer_t = "Page \x01 of \x02";
    d.cur = d.anchor = Pos{4, 10};
    for (auto &q : d.P) q.drop_layout();
    d.changed_from = 0;
    d.version++;
}
