// Documents/Welcome.odt: the first thing to open
#include "doc.h"
#include "layout.h"
#include "files.h"
#include <string.h>
#include <stdio.h>
static Doc d;
static void P(int style, const char *t, int list = 0)
{
    Para q; q.style = (uint8_t)style; q.t = t; q.runs.push_back({(uint16_t)q.t.size(), 0});
    if (list) { q.pa.mask |= PA_LIST; q.pa.list = (uint8_t)list; }
    d.P.push_back(q);
}
static void bold(const char *word)
{
    for (int p = 0; p < (int)d.P.size(); p++) {
        size_t i = d.P[p].t.find(word);
        if (i == std::string::npos) continue;
        d.set_char(Pos{p, (int)i}, Pos{p, (int)(i + strlen(word))}, [](CharAttr &c) { c.mask |= CA_BOLD; c.bold = true; });
    }
}
int main(int argc, char **argv)
{
    d.clear();
    d.P.clear();
    P(S_TITLE, "Welcome to TinyDeck Writer");
    P(S_SUBTITLE, "A word processor for the TinyDeck");
    P(S_BODY, "This screen is the page. The Cardputer has the menus, the toolbars and the sidebar, the way LibreOffice Writer has them. Documents are saved on the SD card in the Documents folder, as .odt (Writer's own format), .docx for Word, or .txt; File \x95 Export as PDF makes a PDF of the pages.");
    P(S_H1, "Getting around");
    P(S_BODY, "Opt opens the menus: File, Edit, View, Insert, Format, Styles, Table, Tools.", 1);
    P(S_BODY, "Fn with ; . , / are the arrows; hold Aa (Shift) to select.", 1);
    P(S_BODY, "Tap the page to put the cursor there, tap twice for a word, hold and drag to select, drag to scroll.", 1);
    P(S_BODY, "Alt+1 to Alt+5 open the sidebar: Properties, Styles, Navigator, Page, Find & Replace. Esc (the ` key) goes back to the text.", 1);
    P(S_H1, "Formatting");
    P(S_BODY, "Ctrl+B, Ctrl+I and Ctrl+U make text bold, italic and underlined. Ctrl+1 to Ctrl+4 make headings, Ctrl+0 is Body Text. Alt+8 starts a bulleted list, Alt+9 a numbered one.");
    P(S_H2, "Handy keys");
    d.cur = d.anchor = Pos{(int)d.P.size(), 0};
    P(S_BODY, "");
    d.cur = d.anchor = Pos{(int)d.P.size() - 1, 0};
    d.insert_table(7, 2);
    const char *cells[] = {"Save / Save As", "Ctrl+S  /  Alt+S", "Undo / Redo", "Ctrl+Z  /  Ctrl+Y", "Find & Replace", "Ctrl+H",
                           "Page break", "Ctrl+Enter", "Spelling", "Alt+7", "Word count", "Alt+W", "Normal / Web view", "Alt+L"};
    int s = d.table_start(d.cur.p);
    for (int k = 0; k < 14; k++) { d.P[s + k].t = cells[k]; d.P[s + k].runs.assign(1, Run{(uint16_t)strlen(cells[k]), 0}); }
    P(S_BODY, "Help \x95 Keyboard Shortcuts (the ? menu) lists the rest. Hold G0 for two seconds to go back to TinyDeck Home: unsaved work is kept and offered back next time.");
    bold("Opt"); bold("Fn"); bold("Alt+1"); bold("Ctrl+B");
    d.page.footer = true;
    d.page.footer_t = "Page \x01 of \x02";
    d.meta.title = "Welcome to TinyDeck Writer";
    d.cur = d.anchor = Pos{0, 0};
    lay::run(d, false, 0);
    std::string err;
    bool ok = files::save(d, argv[1], files::F_ODT, &err);
    printf("%s %s\n", ok ? "ok" : "FAILED", err.c_str());
}
