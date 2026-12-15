// TinyDeck Writer, this screen: the menu bar, the Formatting toolbars, the sidebar (Properties,
// Styles, Navigator, Page, Find & Replace), the status bar, the menus and the dialogs.
#include "app_int.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <algorithm>

using namespace kbd;
using namespace gfx;

// ================================================================ menus
struct MItem {
    const char *label;          // "~" marks the key letter
    const char *keys;
    void (*fn)();
    bool (*on)();               // a check mark / the chosen one
    const MItem *sub;
    bool (*enabled)();
    bool radio;
};
static bool in_table() { return A.doc.P[A.doc.cur.p].tbl != 0; }
static bool has_sel() { return A.doc.has_sel(); }
#define END_ITEMS {nullptr, nullptr, nullptr, nullptr, nullptr, nullptr, false}
#define SEPI {"-", nullptr, nullptr, nullptr, nullptr, nullptr, false}

static const MItem M_ZOOM[] = {
    {"Page ~Width", nullptr, [] { cmd_view_web(false); cmd_zoom(0, 1); }, [] { return !A.view.web && A.view.fit == 1; }, nullptr, nullptr, true},
    {"~Whole Page", nullptr, [] { cmd_view_web(false); cmd_zoom(0, 2); }, [] { return !A.view.web && A.view.fit == 2; }, nullptr, nullptr, true},
    {"~50%", nullptr, [] { cmd_zoom(50, 0); }, [] { return !A.view.fit && A.view.zoom == 50; }, nullptr, nullptr, true},
    {"~75%", nullptr, [] { cmd_zoom(75, 0); }, [] { return !A.view.fit && A.view.zoom == 75; }, nullptr, nullptr, true},
    {"~100%", nullptr, [] { cmd_zoom(100, 0); }, [] { return !A.view.fit && A.view.zoom == 100; }, nullptr, nullptr, true},
    {"1~50%", nullptr, [] { cmd_zoom(150, 0); }, [] { return !A.view.fit && A.view.zoom == 150; }, nullptr, nullptr, true},
    {"~200%", nullptr, [] { cmd_zoom(200, 0); }, [] { return !A.view.fit && A.view.zoom == 200; }, nullptr, nullptr, true},
    SEPI,
    {"Zoom ~In", "Ctrl+=", [] { cmd_zoom_step(1); }, nullptr, nullptr, nullptr, false},
    {"Zoom ~Out", "Ctrl+-", [] { cmd_zoom_step(-1); }, nullptr, nullptr, nullptr, false},
    {"~Zoom...", nullptr, [] { dlg_zoom(); }, nullptr, nullptr, nullptr, false},
    END_ITEMS};
static const MItem M_SIDEBAR[] = {
    {"~Properties", "Alt+1", [] { deck_show(D_PROPS, true); }, [] { return A.deck == D_PROPS; }, nullptr, nullptr, true},
    {"~Styles", "Alt+2", [] { deck_show(D_STYLES, true); }, [] { return A.deck == D_STYLES; }, nullptr, nullptr, true},
    {"~Navigator", "Alt+3", [] { deck_show(D_NAV, true); }, [] { return A.deck == D_NAV; }, nullptr, nullptr, true},
    {"P~age", "Alt+4", [] { deck_show(D_PAGE, true); }, [] { return A.deck == D_PAGE; }, nullptr, nullptr, true},
    {"~Find & Replace", "Alt+5", [] { deck_show(D_FIND, true); }, [] { return A.deck == D_FIND; }, nullptr, nullptr, true},
    END_ITEMS};
static const MItem M_FILE[] = {
    {"~New", "Ctrl+N", cmd_new, nullptr, nullptr, nullptr, false},
    {"~Open...", "Ctrl+O", cmd_open, nullptr, nullptr, nullptr, false},
    {"Recent Doc~uments...", nullptr, dlg_recent, nullptr, nullptr, nullptr, false},
    SEPI,
    {"~Save", "Ctrl+S", [] { cmd_save(); }, nullptr, nullptr, nullptr, false},
    {"Save ~As...", "Alt+S", cmd_save_as, nullptr, nullptr, nullptr, false},
    {"Export as P~DF...", "Ctrl+P", cmd_export_pdf, nullptr, nullptr, nullptr, false},
    {"Export as ~HTML...", nullptr, cmd_export_html, nullptr, nullptr, nullptr, false},
    SEPI,
    {"Propert~ies...", nullptr, dlg_properties, nullptr, nullptr, nullptr, false},
    SEPI,
    {"~Close", "Ctrl+W", cmd_close, nullptr, nullptr, nullptr, false},
    {"E~xit to Home", "Ctrl+Q", cmd_exit, nullptr, nullptr, nullptr, false},
    END_ITEMS};
static const MItem M_EDIT[] = {
    {"~Undo", "Ctrl+Z", cmd_undo, nullptr, nullptr, [] { return A.doc.can_undo(); }, false},
    {"~Redo", "Ctrl+Y", cmd_redo, nullptr, nullptr, [] { return A.doc.can_redo(); }, false},
    SEPI,
    {"Cu~t", "Ctrl+X", cmd_cut, nullptr, nullptr, has_sel, false},
    {"~Copy", "Ctrl+C", cmd_copy, nullptr, nullptr, has_sel, false},
    {"~Paste", "Ctrl+V", cmd_paste, nullptr, nullptr, [] { return !A.clip.paras.empty(); }, false},
    {"Paste ~Unformatted Text", "Alt+V", cmd_paste_plain, nullptr, nullptr, [] { return !A.clip.paras.empty(); }, false},
    {"Select ~All", "Ctrl+A", cmd_select_all, nullptr, nullptr, nullptr, false},
    SEPI,
    {"Find & Rep~lace...", "Ctrl+H", [] { deck_show(D_FIND, true); A.find_field = 1; }, nullptr, nullptr, nullptr, false},
    {"~Find...", "Ctrl+F", [] { deck_show(D_FIND, true); A.find_field = 0; }, nullptr, nullptr, nullptr, false},
    {"~Go to Page...", "Ctrl+G", dlg_goto, nullptr, nullptr, nullptr, false},
    END_ITEMS};
static const MItem M_VIEW[] = {
    {"~Normal", nullptr, [] { cmd_view_web(false); }, [] { return !A.view.web; }, nullptr, nullptr, true},
    {"~Web", "Alt+L", [] { cmd_view_web(true); }, [] { return A.view.web; }, nullptr, nullptr, true},
    SEPI,
    {"~Rulers", nullptr, cmd_ruler, [] { return A.view.ruler; }, nullptr, nullptr, false},
    {"Formatting ~Marks", "Alt+M", cmd_marks, [] { return A.view.marks; }, nullptr, nullptr, false},
    {"~Text Boundaries", nullptr, cmd_bounds, [] { return A.view.bounds; }, nullptr, nullptr, false},
    SEPI,
    {"~Zoom", nullptr, nullptr, nullptr, M_ZOOM, nullptr, false},
    {"~Sidebar", nullptr, nullptr, nullptr, M_SIDEBAR, nullptr, false},
    END_ITEMS};
static const MItem M_FIELD[] = {
    {"Page ~Number", nullptr, [] { cmd_field(1); }, nullptr, nullptr, nullptr, false},
    {"Page ~Count", nullptr, [] { cmd_field(2); }, nullptr, nullptr, nullptr, false},
    END_ITEMS};
static void set_page(const std::function<void(Page &)> &f) { Page p = A.doc.page; f(p); A.doc.set_page(p); doc_changed(); }
static const MItem M_HF[] = {
    {"~Header", nullptr, [] { set_page([](Page &p) { p.header = !p.header; if (p.header && p.header_t.empty()) p.header_t = A.doc.meta.title.empty() ? A.name : A.doc.meta.title; }); }, [] { return A.doc.page.header; }, nullptr, nullptr, false},
    {"~Footer", nullptr, [] { set_page([](Page &p) { p.footer = !p.footer; if (p.footer && p.footer_t.empty()) p.footer_t = "\x01"; }); }, [] { return A.doc.page.footer; }, nullptr, nullptr, false},
    {"Footer with Page ~Numbers", nullptr, [] { set_page([](Page &p) { p.footer = true; p.footer_t = "Page \x01 of \x02"; p.footer_al = AL_CENTER; }); }, nullptr, nullptr, nullptr, false},
    {"~Edit Header Text...", nullptr, [] { dlg_input("Header", "Text (# = page no.)", A.doc.page.header_t, [](const std::string &s) { set_page([s](Page &p) { p.header = true; p.header_t = s; }); }); }, nullptr, nullptr, nullptr, false},
    {"Edit Footer ~Text...", nullptr, [] { dlg_input("Footer", "Text (# = page no.)", A.doc.page.footer_t, [](const std::string &s) { set_page([s](Page &p) { p.footer = true; p.footer_t = s; }); }); }, nullptr, nullptr, nullptr, false},
    END_ITEMS};
static const MItem M_INSERT[] = {
    {"Page ~Break", "Ctrl+Enter", cmd_page_break, nullptr, nullptr, [] { return !in_table(); }, false},
    {"~Table...", "Alt+T", dlg_table, nullptr, nullptr, [] { return !in_table(); }, false},
    {"Special ~Character...", "Alt+C", dlg_special, nullptr, nullptr, nullptr, false},
    SEPI,
    {"Fiel~d", nullptr, nullptr, nullptr, M_FIELD, nullptr, false},
    {"~Header and Footer", nullptr, nullptr, nullptr, M_HF, nullptr, false},
    SEPI,
    {"~Non-breaking Space", "Ctrl+Space", [] { cmd_insert_text("\xA0"); }, nullptr, nullptr, nullptr, false},
    {"~Em Dash  \x97", nullptr, [] { cmd_insert_text("\x97"); }, nullptr, nullptr, nullptr, false},
    {"E~n Dash  \x96", nullptr, [] { cmd_insert_text("\x96"); }, nullptr, nullptr, nullptr, false},
    END_ITEMS};
static const MItem M_TEXT[] = {
    {"~Bold", "Ctrl+B", cmd_bold, [] { return A.doc.char_at(A.doc.cur).bold; }, nullptr, nullptr, false},
    {"~Italic", "Ctrl+I", cmd_italic, [] { return A.doc.char_at(A.doc.cur).italic; }, nullptr, nullptr, false},
    {"~Underline", "Ctrl+U", cmd_underline, [] { return A.doc.char_at(A.doc.cur).under == 1; }, nullptr, nullptr, false},
    {"~Double Underline", "Ctrl+D", cmd_double_underline, [] { return A.doc.char_at(A.doc.cur).under == 2; }, nullptr, nullptr, false},
    {"~Strikethrough", "Alt+X", cmd_strike, [] { return A.doc.char_at(A.doc.cur).strike; }, nullptr, nullptr, false},
    {"Su~perscript", "Alt+P", cmd_super, [] { return A.doc.char_at(A.doc.cur).pos == POS_SUPER; }, nullptr, nullptr, false},
    {"Su~bscript", "Alt+B", cmd_sub, [] { return A.doc.char_at(A.doc.cur).pos == POS_SUB; }, nullptr, nullptr, false},
    SEPI,
    {"UPPER~CASE", "Alt+U", [] { cmd_case(1); }, nullptr, nullptr, nullptr, false},
    {"~lowercase", nullptr, [] { cmd_case(0); }, nullptr, nullptr, nullptr, false},
    {"Se~ntence case", nullptr, [] { cmd_case(2); }, nullptr, nullptr, nullptr, false},
    {"Capitali~ze Every Word", nullptr, [] { cmd_case(3); }, nullptr, nullptr, nullptr, false},
    {"S~mall Capitals Look", nullptr, cmd_caps_toggle, [] { return A.doc.char_at(A.doc.cur).caps != 0; }, nullptr, nullptr, false},
    SEPI,
    {"Increase Si~ze", "Ctrl+]", cmd_grow, nullptr, nullptr, nullptr, false},
    {"Decrease Siz~e", "Ctrl+[", cmd_shrink, nullptr, nullptr, nullptr, false},
    END_ITEMS};
static int cur_line() { return A.doc.para_fmt(A.doc.P[A.doc.cur.p]).line; }
static const MItem M_SPACING[] = {
    {"Line Spacing: ~1", nullptr, [] { cmd_line_spacing(100); }, [] { return cur_line() == 100; }, nullptr, nullptr, true},
    {"Line Spacing: 1.1~5", nullptr, [] { cmd_line_spacing(115); }, [] { return cur_line() == 115; }, nullptr, nullptr, true},
    {"Line Spacing: 1.~5", nullptr, [] { cmd_line_spacing(150); }, [] { return cur_line() == 150; }, nullptr, nullptr, true},
    {"Line Spacing: ~2", nullptr, [] { cmd_line_spacing(200); }, [] { return cur_line() == 200; }, nullptr, nullptr, true},
    SEPI,
    {"~Increase Paragraph Spacing", nullptr, [] { cmd_para_spacing(1); }, nullptr, nullptr, nullptr, false},
    {"~Decrease Paragraph Spacing", nullptr, [] { cmd_para_spacing(-1); }, nullptr, nullptr, nullptr, false},
    END_ITEMS};
static int cur_align() { return A.doc.para_fmt(A.doc.P[A.doc.cur.p]).align; }
static const MItem M_ALIGN[] = {
    {"~Left", "Ctrl+L", [] { cmd_align(AL_LEFT); }, [] { return cur_align() == AL_LEFT; }, nullptr, nullptr, true},
    {"~Centered", "Ctrl+E", [] { cmd_align(AL_CENTER); }, [] { return cur_align() == AL_CENTER; }, nullptr, nullptr, true},
    {"~Right", "Ctrl+R", [] { cmd_align(AL_RIGHT); }, [] { return cur_align() == AL_RIGHT; }, nullptr, nullptr, true},
    {"~Justified", "Ctrl+J", [] { cmd_align(AL_JUSTIFY); }, [] { return cur_align() == AL_JUSTIFY; }, nullptr, nullptr, true},
    END_ITEMS};
static int cur_list() { return A.doc.para_fmt(A.doc.P[A.doc.cur.p]).list; }
static const MItem M_LISTS[] = {
    {"~Unordered List", "Alt+8", [] { cmd_list(LS_BULLET); }, [] { return cur_list() == LS_BULLET; }, nullptr, nullptr, false},
    {"~Ordered List", "Alt+9", [] { cmd_list(LS_NUMBER); }, [] { return cur_list() == LS_NUMBER; }, nullptr, nullptr, false},
    {"~Demote One Level", "Tab", [] { cmd_indent(1); }, nullptr, nullptr, nullptr, false},
    {"~Promote One Level", "Aa+Tab", [] { cmd_indent(-1); }, nullptr, nullptr, nullptr, false},
    END_ITEMS};
static const MItem M_FORMAT[] = {
    {"~Text", nullptr, nullptr, nullptr, M_TEXT, nullptr, false},
    {"~Spacing", nullptr, nullptr, nullptr, M_SPACING, nullptr, false},
    {"~Align Text", nullptr, nullptr, nullptr, M_ALIGN, nullptr, false},
    {"~Lists", nullptr, nullptr, nullptr, M_LISTS, nullptr, false},
    SEPI,
    {"Clear ~Direct Formatting", "Ctrl+M", cmd_clear_direct, nullptr, nullptr, nullptr, false},
    SEPI,
    {"C~haracter...", nullptr, dlg_character, nullptr, nullptr, nullptr, false},
    {"P~aragraph...", nullptr, dlg_paragraph, nullptr, nullptr, nullptr, false},
    {"Pa~ge Style...", nullptr, dlg_page, nullptr, nullptr, nullptr, false},
    SEPI,
    {"Font ~Color...", "Alt+R", [] { dlg_color_pick(false); }, nullptr, nullptr, nullptr, false},
    {"H~ighlighting...", "Alt+H", [] { dlg_color_pick(true); }, nullptr, nullptr, nullptr, false},
    END_ITEMS};
static int cur_style() { return A.doc.P[A.doc.cur.p].style; }
#define STYLE_ITEM(lbl, keys, s) {lbl, keys, [] { cmd_style(s); }, [] { return cur_style() == s; }, nullptr, nullptr, true}
static const MItem M_STYLES[] = {
    STYLE_ITEM("~Default Paragraph Style", "Ctrl+5", S_DEFAULT),
    STYLE_ITEM("~Body Text", "Ctrl+0", S_BODY),
    STYLE_ITEM("~Title", nullptr, S_TITLE),
    STYLE_ITEM("~Subtitle", nullptr, S_SUBTITLE),
    STYLE_ITEM("Heading ~1", "Ctrl+1", S_H1),
    STYLE_ITEM("Heading ~2", "Ctrl+2", S_H2),
    STYLE_ITEM("Heading ~3", "Ctrl+3", S_H3),
    STYLE_ITEM("Heading ~4", "Ctrl+4", S_H4),
    STYLE_ITEM("~Quotations", nullptr, S_QUOTE),
    STYLE_ITEM("~Preformatted Text", nullptr, S_PRE),
    STYLE_ITEM("~Caption", nullptr, S_CAPTION),
    END_ITEMS};
static const MItem M_TABLE[] = {
    {"~Insert Table...", "Alt+T", dlg_table, nullptr, nullptr, [] { return !in_table(); }, false},
    SEPI,
    {"Insert Rows ~Above", nullptr, [] { A.doc.table_insert_row(false); doc_changed(); }, nullptr, nullptr, in_table, false},
    {"Insert Rows ~Below", nullptr, [] { A.doc.table_insert_row(true); doc_changed(); }, nullptr, nullptr, in_table, false},
    {"Insert Columns Be~fore", nullptr, [] { A.doc.table_insert_col(false); doc_changed(); }, nullptr, nullptr, in_table, false},
    {"Insert Columns Af~ter", nullptr, [] { A.doc.table_insert_col(true); doc_changed(); }, nullptr, nullptr, in_table, false},
    SEPI,
    {"Delete ~Rows", nullptr, [] { A.doc.table_delete_row(); doc_changed(); }, nullptr, nullptr, in_table, false},
    {"Delete ~Columns", nullptr, [] { A.doc.table_delete_col(); doc_changed(); }, nullptr, nullptr, in_table, false},
    {"~Delete Table", nullptr, [] { A.doc.table_delete(); doc_changed(); }, nullptr, nullptr, in_table, false},
    END_ITEMS};
static const MItem M_AUTOC[] = {
    {"~While Typing", nullptr, [] { A.autocorrect = !A.autocorrect; save_settings(); }, [] { return A.autocorrect; }, nullptr, nullptr, false},
    {"~Options...", nullptr, dlg_autocorrect, nullptr, nullptr, nullptr, false},
    END_ITEMS};
static const MItem M_TOOLS[] = {
    {"~Spelling...", "Alt+7", cmd_spelling, nullptr, nullptr, nullptr, false},
    {"~Automatic Spell Checking", nullptr, [] { A.autospell = !A.autospell; save_settings(); mark_view(); }, [] { return A.autospell; }, nullptr, nullptr, false},
    {"~Word Count...", "Alt+W", dlg_word_count, nullptr, nullptr, nullptr, false},
    SEPI,
    {"Auto~Correct", nullptr, nullptr, nullptr, M_AUTOC, nullptr, false},
    SEPI,
    {"~Options...", nullptr, dlg_options, nullptr, nullptr, nullptr, false},
    END_ITEMS};
static const MItem M_HELP[] = {
    {"~Keyboard Shortcuts", nullptr, dlg_keys, nullptr, nullptr, nullptr, false},
    {"~About microDeck Writer", nullptr, dlg_about, nullptr, nullptr, nullptr, false},
    END_ITEMS};
struct Menu { const char *title; const MItem *items; };
static const Menu MENUS[] = {{"File", M_FILE}, {"Edit", M_EDIT}, {"View", M_VIEW}, {"Insert", M_INSERT}, {"Format", M_FORMAT},
                             {"Styles", M_STYLES}, {"Table", M_TABLE}, {"Tools", M_TOOLS}, {"?", M_HELP}};
static const int NMENUS = sizeof MENUS / sizeof MENUS[0];
static int count_items(const MItem *m) { int n = 0; while (m[n].label) n++; return n; }
static bool item_enabled(const MItem &it) { return it.label[0] != '-' && (!it.enabled || it.enabled()); }

// ================================================================ drawing helpers
static int menu_x[NMENUS + 1];
static void label_mn(int x, int y, const char *s, uint16_t c, int font, bool underline_key)
{
    // a label with ~ before its key letter: the letter underlined
    char buf[96];
    int n = 0, key = -1;
    for (const char *p = s; *p && n < 94; p++) {
        if (*p == '~') { key = n; continue; }
        buf[n++] = *p;
    }
    buf[n] = 0;
    gfx::text(x, y, buf, c, font);
    if (underline_key && key >= 0 && key < n) {
        int kx = x + textn_w(buf, key, font), kw = textn_w(buf + key, 1, font);
        hline(kx, y + 1, kw, c);
    }
}
static std::string plain(const char *s) { std::string o; for (; *s; s++) if (*s != '~') o += *s; return o; }
static char mnemonic(const char *s) { const char *t = strchr(s, '~'); return t && t[1] ? (char)tolower((unsigned char)t[1]) : 0; }

static void icon_lines(int x, int y, int al)
{
    // four lines like an aligned paragraph
    static const int W[4] = {10, 7, 10, 6};
    uint16_t c = C(col::ICON);
    for (int i = 0; i < 4; i++) {
        int w = al == AL_JUSTIFY ? 10 : W[i];
        int lx = al == AL_CENTER ? x + (10 - w) / 2 : al == AL_RIGHT ? x + 10 - w : x;
        hline(lx, y + i * 3, w, c);
    }
}
static void tiny_digit(int x, int y, int d, uint16_t c)
{
    static const uint8_t G[3][5] = {{2, 6, 2, 2, 7}, {6, 1, 2, 4, 7}, {6, 1, 6, 1, 6}};
    for (int j = 0; j < 5; j++)
        for (int i = 0; i < 3; i++)
            if ((G[d][j] >> (2 - i)) & 1) pset(x + i, y + j, c);
}
// a toolbar button: icon id, on (pressed look)
enum Icon { IC_BOLD, IC_ITALIC, IC_UNDER, IC_STRIKE, IC_SUPER, IC_SUB, IC_COLOR, IC_HILITE, IC_AL_L, IC_AL_C, IC_AL_R, IC_AL_J,
            IC_BULLET, IC_NUMBER, IC_OUTDENT, IC_INDENT, IC_MARKS };
static void button(int x, int y, Icon ic, bool on, uint32_t extra = 0)
{
    const int S2 = 14;
    if (on) round_rect(x, y, S2, S2, C(col::BTN_ON), C(col::BTN_ON_EDGE));
    uint16_t c = C(col::ICON);
    int cx = x + 2, cy = y + 2;
    switch (ic) {
        case IC_BOLD: text_center(x + 7, y + 11, "B", c, gfx::B); break;
        case IC_ITALIC: text_center(x + 7, y + 11, "I", c, gfx::I); break;
        case IC_UNDER: text_center(x + 7, y + 10, "U", c, gfx::S); hline(x + 3, y + 12, 8, c); break;
        case IC_STRIKE: text_center(x + 7, y + 11, "S", c, gfx::S); hline(x + 2, y + 7, 10, C(col::ERR)); break;
        case IC_SUPER: text(x + 2, y + 12, "x", c, gfx::S); text(x + 8, y + 7, "2", C(col::ICON_BLUE), gfx::T); break;
        case IC_SUB: text(x + 2, y + 10, "x", c, gfx::S); text(x + 8, y + 14, "2", C(col::ICON_BLUE), gfx::T); break;
        case IC_COLOR: text_center(x + 7, y + 10, "A", c, gfx::B); rect(x + 2, y + 11, 10, 2, C(extra)); break;
        case IC_HILITE:
            line(x + 4, y + 9, x + 9, y + 3, c); line(x + 5, y + 10, x + 10, y + 4, c); line(x + 9, y + 3, x + 11, y + 5, c);
            pset(x + 4, y + 10, c);
            rect(x + 2, y + 11, 10, 2, C(extra));
            break;
        case IC_AL_L: icon_lines(cx, cy + 1, AL_LEFT); break;
        case IC_AL_C: icon_lines(cx, cy + 1, AL_CENTER); break;
        case IC_AL_R: icon_lines(cx, cy + 1, AL_RIGHT); break;
        case IC_AL_J: icon_lines(cx, cy + 1, AL_JUSTIFY); break;
        case IC_BULLET:
            for (int i = 0; i < 3; i++) { rect(cx, cy + 1 + i * 4, 2, 2, C(col::ICON_BLUE)); hline(cx + 4, cy + 1 + i * 4, 6, c); }
            break;
        case IC_NUMBER:
            for (int i = 0; i < 3; i++) { tiny_digit(cx - 1, cy - 1 + i * 4, i, C(col::ICON_BLUE)); hline(cx + 4, cy + 1 + i * 4, 6, c); }
            break;
        case IC_OUTDENT: case IC_INDENT:
            for (int i = 0; i < 4; i++) hline(cx + (i == 1 || i == 2 ? 4 : 0), cy + 1 + i * 3, i == 1 || i == 2 ? 6 : 10, c);
            if (ic == IC_INDENT) tri(cx, cy + 4, cx, cy + 8, cx + 2, cy + 6, C(col::ICON_BLUE));
            else tri(cx + 2, cy + 4, cx + 2, cy + 8, cx, cy + 6, C(col::ICON_BLUE));
            break;
        case IC_MARKS: text_center(x + 7, y + 11, "\xB6", on ? c : C(col::ICON), gfx::B); break;
    }
}
static void combo(int x, int y, int w, const char *s, bool focus)
{
    round_rect(x, y, w, 14, C(col::INPUT), C(focus ? col::ACCENT : col::INPUT_EDGE));
    text(x + 3, y + 10, s, C(col::TEXT), gfx::T, w - 13);
    tri(x + w - 8, y + 6, x + w - 3, y + 6, x + w - 6, y + 9, C(col::ICON));
}

// ================================================================ the parts of the screen
static void draw_menubar()
{
    rect(0, 0, W, MENU_H, C(col::MENU));
    hline(0, MENU_H - 1, W, C(col::SEP));
    int x = 0;
    for (int i = 0; i < NMENUS; i++) {
        int w = text_w(MENUS[i].title, gfx::CN) + 4;
        menu_x[i] = x;
        bool open = A.focus == F_MENU && A.menu == i;
        if (open) rect(x, 0, w, MENU_H - 1, C(col::ACCENT));
        text(x + 2, 9, MENUS[i].title, C(open ? col::SEL_TEXT : col::TEXT), gfx::CN);
        x += w;
    }
    menu_x[NMENUS] = x;
}
static void draw_toolbars()
{
    rect(0, TB1_Y, W, TB_H * 2, C(col::BG));
    Doc &d = A.doc;
    const Para &q = d.P[std::min(d.cur.p, (int)d.P.size() - 1)];
    CharFmt f = d.char_at(d.has_sel() ? d.sel_a() : d.cur);
    if (d.has_sel()) { const Para &qa = d.P[d.sel_a().p]; f = d.char_fmt(qa, qa.attr_at(d.sel_a().o)); }
    ParaFmt pf = d.para_fmt(q);
    int y = TB1_Y + 1;
    combo(2, y, 80, STYLES[q.style].name, false);
    combo(84, y, 82, FAM_NAME[f.fam % 3], false);
    char sz[8];
    snprintf(sz, sizeof sz, f.size % 2 ? "%d.5" : "%d", f.size / 2);
    combo(168, y, 26, sz, false);
    button(196, y, IC_BOLD, f.bold);
    button(211, y, IC_ITALIC, f.italic);
    button(226, y, IC_UNDER, f.under != 0);
    y = TB2_Y + 1;
    int x = 2;
    auto sep = [&]() { vline(x + 1, y + 2, 10, C(col::SEP)); x += 4; };
    button(x, y, IC_STRIKE, f.strike); x += 15;
    button(x, y, IC_SUPER, f.pos == POS_SUPER); x += 15;
    button(x, y, IC_SUB, f.pos == POS_SUB); x += 15;
    sep();
    button(x, y, IC_COLOR, false, (f.color & 0xFFFFFF) ? f.color : 0xC9211E); x += 15;
    button(x, y, IC_HILITE, f.hilite >= 0, f.hilite >= 0 ? (uint32_t)f.hilite : 0xFFFF00); x += 15;
    sep();
    button(x, y, IC_AL_L, pf.align == AL_LEFT); x += 15;
    button(x, y, IC_AL_C, pf.align == AL_CENTER); x += 15;
    button(x, y, IC_AL_R, pf.align == AL_RIGHT); x += 15;
    button(x, y, IC_AL_J, pf.align == AL_JUSTIFY); x += 15;
    sep();
    button(x, y, IC_BULLET, pf.list == LS_BULLET); x += 15;
    button(x, y, IC_NUMBER, pf.list == LS_NUMBER); x += 15;
    sep();
    button(x, y, IC_OUTDENT, false); x += 15;
    button(x, y, IC_INDENT, false); x += 15;
    sep();
    button(x, y, IC_MARKS, A.view.marks); x += 15;
    hline(0, TB2_Y + TB_H - 1, W, C(col::SEP));
}

// ---- the sidebar
struct Row { std::string label, value; int kind; bool bold; int font; int indent; };   // kind: 0 value, 1 input, 2 check, 3 button, 4 header
static const char *const PAGE_FORMATS[] = {"A4", "A5", "Letter", "Legal"};
static const int PAGE_W[] = {11906, 8391, 12240, 12240}, PAGE_H[] = {16838, 11906, 15840, 20160};
static int page_format(const Page &p)
{
    int w = std::min(p.w, p.h), h = std::max(p.w, p.h);
    for (int i = 0; i < 4; i++) if (abs(PAGE_W[i] - w) < 60 && abs(PAGE_H[i] - h) < 60) return i;
    return -1;
}
static std::vector<int> s_nav;   // the Navigator's rows: paragraphs
static std::vector<Row> deck_rows()
{
    std::vector<Row> r;
    Doc &d = A.doc;
    const Para &q = d.P[std::min(d.cur.p, (int)d.P.size() - 1)];
    ParaFmt pf = d.para_fmt(q);
    CharFmt f = d.char_at(d.cur);
    static const char *AL[4] = {"Left", "Centered", "Right", "Justified"};
    static const char *LS[3] = {"None", "Bullets \x95", "Numbers 1."};
    char b[32];
    switch (A.deck) {
        case D_PROPS:
            r.push_back({"Font", FAM_NAME[f.fam % 3], 0, false, gfx::S, 0});
            snprintf(b, sizeof b, f.size % 2 ? "%d.5 pt" : "%d pt", f.size / 2);
            r.push_back({"Size", b, 0, false, gfx::S, 0});
            r.push_back({"Alignment", AL[pf.align & 3], 0, false, gfx::S, 0});
            r.push_back({"Above paragraph", fmt_len(pf.before), 0, false, gfx::S, 0});
            r.push_back({"Below paragraph", fmt_len(pf.after), 0, false, gfx::S, 0});
            snprintf(b, sizeof b, pf.line == 100 ? "Single" : pf.line == 150 ? "1.5 Lines" : pf.line == 200 ? "Double" : "%d%%", pf.line);
            r.push_back({"Line spacing", b, 0, false, gfx::S, 0});
            r.push_back({"Before text", fmt_len(pf.ind_l), 0, false, gfx::S, 0});
            r.push_back({"After text", fmt_len(pf.ind_r), 0, false, gfx::S, 0});
            r.push_back({"First line", fmt_len(pf.ind_f), 0, false, gfx::S, 0});
            r.push_back({"List", LS[pf.list % 3], 0, false, gfx::S, 0});
            snprintf(b, sizeof b, "%d", pf.level + 1);
            r.push_back({"List level", pf.list ? b : "-", 0, false, gfx::S, 0});
            break;
        case D_STYLES:
            for (int s = 0; s < S_COUNT; s++) {
                if (s == S_HEADER || s == S_FOOTER || s == S_TABLE) continue;
                int font = (STYLES[s].bold ? gfx::B : STYLES[s].italic ? gfx::I : STYLES[s].fam == FAM_SERIF ? gfx::R : gfx::S);
                const char *k = s == S_BODY ? "Ctrl+0" : s == S_H1 ? "Ctrl+1" : s == S_H2 ? "Ctrl+2" : s == S_H3 ? "Ctrl+3" : s == S_H4 ? "Ctrl+4" : s == S_DEFAULT ? "Ctrl+5" : "";
                r.push_back({std::string(q.style == s ? SYM_DOT " " : "   ") + STYLES[s].name, k, 3, false, font, s});
            }
            break;
        case D_NAV: {
            s_nav.clear();
            view_layout(d, A.view);
            for (int p = 0; p < (int)d.P.size() && s_nav.size() < 200; p++) {
                int s = d.P[p].style;
                int lv = s == S_TITLE ? 0 : s == S_H1 ? 1 : s == S_H2 ? 2 : s == S_H3 ? 3 : s == S_H4 ? 4 : -1;
                if (lv < 0 || d.P[p].tbl) continue;
                std::string t = d.P[p].t.empty() ? std::string("(empty)") : d.P[p].t;
                snprintf(b, sizeof b, "%d", d.P[p].L.empty() ? 1 : d.P[p].L[0].pg + 1);
                r.push_back({t, A.view.web ? "" : b, 3, lv <= 1, lv <= 1 ? gfx::B : gfx::S, std::max(0, lv - 1) * 8});
                s_nav.push_back(p);
            }
            if (r.empty()) r.push_back({"No headings yet: Ctrl+1 makes one", "", 4, false, gfx::S, 0});
            break;
        }
        case D_PAGE: {
            const Page &p = d.page;
            int fmt = page_format(p);
            r.push_back({"Format", fmt >= 0 ? PAGE_FORMATS[fmt] : "Custom", 0, false, gfx::S, 0});
            r.push_back({"Orientation", p.w > p.h ? "Landscape" : "Portrait", 0, false, gfx::S, 0});
            r.push_back({"Left margin", fmt_len(p.ml), 0, false, gfx::S, 0});
            r.push_back({"Right margin", fmt_len(p.mr), 0, false, gfx::S, 0});
            r.push_back({"Top margin", fmt_len(p.mt), 0, false, gfx::S, 0});
            r.push_back({"Bottom margin", fmt_len(p.mb), 0, false, gfx::S, 0});
            r.push_back({"Header", p.header ? "On" : "Off", 2, false, gfx::S, 0});
            std::string ht = p.header_t;
            for (auto &c : ht) if (c == 1) c = '#'; else if (c == 2) c = '*';
            r.push_back({"Header text", ht.empty() ? "(none)" : ht, 1, false, gfx::S, 0});
            r.push_back({"Footer", p.footer ? "On" : "Off", 2, false, gfx::S, 0});
            std::string ft = p.footer_t;
            for (auto &c : ft) if (c == 1) c = '#'; else if (c == 2) c = '*';
            r.push_back({"Footer text", ft.empty() ? "(none)" : ft, 1, false, gfx::S, 0});
            r.push_back({"Page numbers in footer", "", 3, false, gfx::S, 0});
            break;
        }
        case D_FIND: {
            r.push_back({"Find", A.find, 1, false, gfx::S, 0});
            r.push_back({"Replace", A.repl, 1, false, gfx::S, 0});
            r.push_back({"Match case", A.mcase ? "On" : "Off", 2, false, gfx::S, 0});
            r.push_back({"Whole words only", A.words ? "On" : "Off", 2, false, gfx::S, 0});
            r.push_back({"Find Next", "", 3, false, gfx::S, 0});
            r.push_back({"Find Previous", "", 3, false, gfx::S, 0});
            r.push_back({"Replace", "", 3, false, gfx::S, 0});
            r.push_back({"Replace All", "", 3, false, gfx::S, 0});
            break;
        }
        default: break;
    }
    return r;
}
static const char *const DECK_NAME[D_COUNT] = {"Properties", "Styles", "Navigator", "Page", "Find & Replace"};
static void deck_icon(int x, int y, int d, bool on)
{
    uint16_t c = C(on ? col::ACCENT : col::ICON);
    switch (d) {
        case D_PROPS: for (int i = 0; i < 3; i++) { hline(x + 1, y + 2 + i * 3, 8, c); rect(x + 2 + i * 2, y + 1 + i * 3, 2, 3, c); } break;
        case D_STYLES: text(x + 1, y + 9, "A", c, gfx::B); pset(x + 8, y + 2, c); line(x + 7, y + 8, x + 9, y + 2, c); break;
        case D_NAV: frame(x + 1, y + 1, 8, 8, c); tri(x + 5, y + 2, x + 3, y + 7, x + 7, y + 7, c); break;
        case D_PAGE: frame(x + 2, y, 7, 10, c); hline(x + 3, y + 3, 4, c); hline(x + 3, y + 5, 4, c); hline(x + 3, y + 7, 3, c); break;
        case D_FIND: gfx::rect(x + 1, y + 1, 1, 1, c); frame(x + 1, y + 1, 6, 6, c); line(x + 6, y + 6, x + 9, y + 9, c); break;
    }
}
static void draw_deck()
{
    int x0 = 0, w = W - TABS_W;
    rect(0, DECK_Y, W, DECK_H, C(col::BG));
    // the tab bar on the right, as Writer's sidebar has it
    rect(w, DECK_Y, TABS_W, DECK_H, C(col::DECK_TITLE));
    vline(w, DECK_Y, DECK_H, C(col::SEP));
    for (int i = 0; i < D_COUNT; i++) {
        int ty = DECK_Y + 2 + i * 15;
        if (i == A.deck) rect(w + 1, ty - 1, TABS_W - 1, 13, C(col::BTN_ON));
        deck_icon(w + 2, ty + 1, i, i == A.deck);
    }
    bool focus = A.focus == F_DECK;
    rect(x0, DECK_Y, w, 11, C(col::DECK_TITLE));
    text(x0 + 3, DECK_Y + 9, DECK_NAME[A.deck], C(col::TEXT), gfx::B);
    // the document's name (Writer has it in the title bar), a dot when it has changes
    std::string nm = focus ? std::string("Esc: back") : A.name;
    if (A.deck == D_FIND && !A.find.empty()) nm.clear();   // the count goes there
    int nx = text_right(w - 3, DECK_Y + 9, fit(nm.c_str(), w - 80, gfx::T), C(col::DIM), gfx::T);
    if (!focus && A.doc.dirty) rect(w - 6 - text_w(fit(nm.c_str(), w - 80, gfx::T), gfx::T), DECK_Y + 4, 3, 3, C(col::ERR));
    (void)nx;
    std::vector<Row> rows = deck_rows();
    const int RH = 11, top_y = DECK_Y + 12;
    int vis = (DECK_H - 12) / RH;
    if (A.deck_sel >= (int)rows.size()) A.deck_sel = std::max(0, (int)rows.size() - 1);
    if (A.deck_sel < A.deck_top) A.deck_top = A.deck_sel;
    if (A.deck_sel >= A.deck_top + vis) A.deck_top = A.deck_sel - vis + 1;
    if (A.deck_top > std::max(0, (int)rows.size() - vis)) A.deck_top = std::max(0, (int)rows.size() - vis);
    clip(0, top_y, w, DECK_H - 12);
    for (int i = A.deck_top; i < (int)rows.size() && i < A.deck_top + vis; i++) {
        const Row &r = rows[i];
        int y = top_y + (i - A.deck_top) * RH;
        bool sel = focus && i == A.deck_sel;
        if (sel) rect(x0 + 1, y, w - 2, RH, C(col::SEL));
        uint16_t tc = C(col::TEXT);
        if (r.kind == 4) { text(x0 + 4, y + 8, r.label.c_str(), C(col::DIM), gfx::T); continue; }
        if (A.deck == D_STYLES || A.deck == D_NAV) {
            text(x0 + 4 + (A.deck == D_NAV ? r.indent : 0), y + 9, r.label.c_str(), tc, r.font, w - 44 - (A.deck == D_NAV ? r.indent : 0));
            text_right(w - 4, y + 9, r.value.c_str(), C(col::DIM), gfx::T);
            continue;
        }
        if (r.kind == 3) {   // a button
            int bw = text_w(r.label.c_str(), gfx::S) + 12;
            round_rect(x0 + 4, y, bw, RH, C(sel ? col::ACCENT : col::MENU), C(sel ? col::ACCENT : col::INPUT_EDGE));
            text(x0 + 10, y + 9, r.label.c_str(), C(sel ? col::SEL_TEXT : col::TEXT), gfx::S);
            continue;
        }
        text(x0 + 4, y + 9, r.label.c_str(), tc, gfx::S);
        int vx = x0 + 104, vw = w - vx - 4;
        if (r.kind == 1) {   // an input
            round_rect(vx, y, vw, RH, C(col::INPUT), C(sel ? col::ACCENT : col::INPUT_EDGE));
            const char *s = fit(r.value.c_str(), vw - 6, gfx::S);
            int tx = text(vx + 3, y + 9, s, tc, gfx::S);
            if (sel && A.deck == D_FIND) vline(std::min(tx, vx + vw - 3), y + 2, RH - 4, C(col::TEXT));
        } else if (r.kind == 2) {
            bool on = r.value == "On";
            round_rect(vx, y + 1, 9, 9, C(col::INPUT), C(col::INPUT_EDGE));
            if (on) text(vx + 1, y + 9, SYM_CHECK, C(col::ACCENT), gfx::S);
        } else {
            if (sel) { text(vx, y + 9, SYM_LEFT, C(col::ACCENT), gfx::S); text_right(vx + vw, y + 9, SYM_RIGHT, C(col::ACCENT), gfx::S); }
            text(vx + 9, y + 9, r.value.c_str(), tc, gfx::S, vw - 18);
        }
    }
    clip(0, 0, W, H);
    if (A.deck == D_FIND && !A.find.empty()) {
        char m[40];
        snprintf(m, sizeof m, "%d match%s", (int)A.marks.size(), A.marks.size() == 1 ? "" : "es");
        text_right(w - 3, DECK_Y + 9, m, C(A.marks.empty() ? col::ERR : col::DIM), gfx::T);
    }
}
static int s_words, s_chars, s_sel_w, s_sel_c;
static uint32_t s_count_ver = ~0u;
static void draw_status()
{
    rect(0, STATUS_Y, W, STATUS_H, C(col::STATUS));
    hline(0, STATUS_Y, W, C(col::SEP));
    int y = STATUS_Y + 9;
    Doc &d = A.doc;
    if (!A.msg.empty()) {
        uint32_t c = A.msg_level == 2 ? col::ERR : A.msg_level == 1 ? col::WARN : col::ACCENT;
        rect(0, STATUS_Y + 1, 3, STATUS_H - 1, C(c));
        text(6, y, A.msg.c_str(), C(A.msg_level ? c : col::TEXT), gfx::T, W - 10);
        return;
    }
    if (s_count_ver != d.version) {
        int cn;
        d.count(Pos{0, 0}, Pos{(int)d.P.size() - 1, (int)d.P.back().t.size()}, &s_words, &s_chars, &cn);
        s_count_ver = d.version;
    }
    char b[80];
    int pages = d.F.pages, page = A.view.cur_page + 1;
    if (A.view.web) snprintf(b, sizeof b, "Web");
    else snprintf(b, sizeof b, "Page %d of %d", std::min(page, pages), pages);
    int x = text(3, y, b, C(col::TEXT), gfx::T);
    vline(x + 3, STATUS_Y + 2, STATUS_H - 4, C(col::SEP));
    if (d.has_sel()) {
        int cn;
        d.count(d.sel_a(), d.sel_b(), &s_sel_w, &s_sel_c, &cn);
        snprintf(b, sizeof b, "%d of %d words, %d chars", s_sel_w, s_words, s_sel_c);
    } else snprintf(b, sizeof b, "%d words, %d characters", s_words, s_chars);
    x = text(x + 7, y, b, C(col::TEXT), gfx::T);
    snprintf(b, sizeof b, "%d%%", A.view.zoom);
    int zx = text_right(W - 3, y, b, C(col::TEXT), gfx::T);
    (void)zx;
    // the zoom slider, as Writer's status bar has it
    int sx = W - 3 - text_w(b, gfx::T) - 34;
    if (sx > x + 4) {
        hline(sx, STATUS_Y + 6, 28, C(col::DIM));
        int k = sx + std::max(0, std::min(28, (A.view.zoom - 20) * 28 / 280));
        rect(k - 1, STATUS_Y + 3, 3, 7, C(col::ICON));
    }
    if (d.dirty) rect(sx - 7, STATUS_Y + 4, 4, 4, C(col::ERR));
}

// ---- a menu's drop-down
static int dropdown_w(const MItem *m)
{
    int w = 0;
    for (int i = 0; m[i].label; i++) {
        if (m[i].label[0] == '-') continue;
        int lw = text_w(plain(m[i].label).c_str(), gfx::S) + (m[i].keys ? text_w(m[i].keys, gfx::T) + 12 : 0) + (m[i].sub ? 10 : 0);
        w = std::max(w, lw);
    }
    return std::min(W - 4, w + 22);
}
static int item_h(const MItem &it) { return it.label[0] == '-' ? 5 : 12; }
static void draw_dropdown(const MItem *m, int x, int y, int sel, bool active, int *out_w)
{
    int n = count_items(m), w = dropdown_w(m);
    if (x + w > W - 1) x = W - 1 - w;
    if (x < 0) x = 0;
    // what fits: scroll so the chosen one shows
    int maxh = H - y - 2, first = 0;
    auto height = [&](int a, int b) { int h = 0; for (int i = a; i < b; i++) h += item_h(m[i]); return h; };
    while (height(first, sel + 1) > maxh - 4 && first < sel) first++;
    int last = first;
    while (last < n && height(first, last + 1) <= maxh - 4) last++;
    int h = height(first, last) + 4;
    rect(x + 2, y + 2, w, h, C(0xA0A0A0));
    rect(x, y, w, h, C(col::MENU));
    frame(x, y, w, h, C(col::SEP));
    int yy = y + 2;
    for (int i = first; i < last; i++) {
        const MItem &it = m[i];
        if (it.label[0] == '-') { hline(x + 4, yy + 2, w - 8, C(col::SEP)); yy += 5; continue; }
        bool en = item_enabled(it), s = i == sel;
        if (s) rect(x + 1, yy, w - 2, 12, C(active ? col::ACCENT : col::SEL));
        uint16_t tc = C(s && active ? col::SEL_TEXT : en ? col::TEXT : col::DISABLED);
        if (it.on && it.on()) {
            if (it.radio) { rect(x + 5, yy + 4, 4, 4, tc); }
            else text(x + 3, yy + 10, SYM_CHECK, tc, gfx::S);
        }
        label_mn(x + 13, yy + 9, it.label, tc, gfx::S, en);
        if (it.keys) text_right(x + w - (it.sub ? 12 : 4), yy + 9, it.keys, C(s && active ? col::SEL_TEXT : col::DIM), gfx::T);
        if (it.sub) tri(x + w - 8, yy + 3, x + w - 8, yy + 9, x + w - 5, yy + 6, tc);
        yy += 12;
    }
    if (first > 0) tri(x + w / 2 - 3, y + 3, x + w / 2 + 3, y + 3, x + w / 2, y, C(col::DIM));
    if (out_w) *out_w = w;
}
static int item_y(const MItem *m, int sel)
{
    int y = 2;
    for (int i = 0; i < sel; i++) y += item_h(m[i]);
    return y;
}

// ---- dialogs
static const int DLG_ROW = 14, DLG_TOP = 14;
struct DRow { int a, b; };   // fields [a, b): a row (buttons side by side)
static std::vector<DRow> dlg_rows(const Dialog &g)
{
    std::vector<DRow> r;
    for (int i = 0; i < (int)g.f.size();) {
        int j = i + 1;
        if (g.f[i].type == Field::BUTTON) while (j < (int)g.f.size() && g.f[j].type == Field::BUTTON && j - i < 3) j++;
        r.push_back({i, j});
        i = j;
    }
    return r;
}
static int row_of(const Dialog &g, int f)
{
    auto r = dlg_rows(g);
    for (int i = 0; i < (int)r.size(); i++) if (f >= r[i].a && f < r[i].b) return i;
    return 0;
}
static bool selectable(const Field &f) { return f.type != Field::LABEL && f.type != Field::SEP && f.enabled; }
static std::string field_value(const Field &f)
{
    switch (f.type) {
        case Field::NUM: return f.show ? f.show(*f.val) : std::to_string(*f.val);
        case Field::CHOICE: return f.choices.empty() ? "" : f.choices[std::max(0, std::min((int)f.choices.size() - 1, *f.val))];
        default: return "";
    }
}
static void draw_dialog(Dialog &g)
{
    // the whole screen, a title bar in the accent colour
    rect(0, 0, W, H, C(col::BG));
    rect(0, 0, W, 13, C(col::ACCENT));
    text(5, 10, g.title.c_str(), C(col::SEL_TEXT), gfx::B, W - 10);
    int bottom = H - (g.hint.empty() ? 2 : 12);
    if (!g.hint.empty()) {
        rect(0, H - 11, W, 11, C(col::STATUS));
        hline(0, H - 11, W, C(col::SEP));
        text(4, H - 3, g.hint.c_str(), C(col::DIM), gfx::T, W - 8);
    }
    if (g.list && g.grid) {
        int cols = g.cols, cw = (W - 8) / cols, ch = 15;
        int rows = (bottom - DLG_TOP - 14) / ch;
        int srow = g.sel / cols;
        if (srow < g.top) g.top = srow;
        if (srow >= g.top + rows) g.top = srow - rows + 1;
        for (int i = g.top * cols; i < (int)g.items.size() && i < (g.top + rows) * cols; i++) {
            int r = i / cols - g.top, c = i % cols;
            int x = 4 + c * cw, y = DLG_TOP + 2 + r * ch;
            bool s = i == g.sel;
            if (s) round_rect(x, y, cw, ch, C(col::ACCENT), C(col::ACCENT));
            text_center(x + cw / 2, y + 12, g.items[i].label.c_str(), C(s ? col::SEL_TEXT : col::TEXT), gfx::M);
        }
        // the chosen one, bigger, with its name
        const ListItem &it = g.items[std::min(g.sel, (int)g.items.size() - 1)];
        int y = DLG_TOP + 4 + rows * ch;
        text(6, y + 9, it.detail.c_str(), C(col::TEXT), gfx::S, W - 12);
        return;
    }
    if (g.list) {
        const int RH = 12;
        int vis = (bottom - DLG_TOP - 2) / RH;
        if (g.sel < g.top) g.top = g.sel;
        if (g.sel >= g.top + vis) g.top = g.sel - vis + 1;
        for (int i = g.top; i < (int)g.items.size() && i < g.top + vis; i++) {
            const ListItem &it = g.items[i];
            int y = DLG_TOP + 2 + (i - g.top) * RH;
            bool s = i == g.sel;
            if (s) rect(1, y, W - 2, RH, C(col::ACCENT));
            uint16_t tc = C(s ? col::SEL_TEXT : col::TEXT);
            int x = 4 + it.indent;
            if (it.icon == 1) { rect(x, y + 4, 9, 6, C(0xE5B33A)); rect(x, y + 3, 4, 2, C(0xE5B33A)); x += 13; }
            else if (it.icon == 2) { rect(x + 1, y + 2, 7, 9, C(col::INPUT)); frame(x + 1, y + 2, 7, 9, C(s ? col::SEL_TEXT : col::ICON_BLUE)); x += 13; }
            else if (it.icon == 3) { text(x, y + 10, SYM_CHECK, tc, gfx::S); x += 13; }
            int dw = it.detail.empty() ? 0 : text_w(it.detail.c_str(), gfx::T) + 8;
            text(x, y + 10, it.label.c_str(), tc, it.bold ? gfx::B : gfx::S, W - x - 4 - dw);
            if (dw) text_right(W - 4, y + 9, it.detail.c_str(), C(s ? col::SEL_TEXT : col::DIM), gfx::T);
        }
        if ((int)g.items.size() > vis) {   // a scroll bar
            int th = std::max(6, (bottom - DLG_TOP) * vis / (int)g.items.size());
            int ty = DLG_TOP + (bottom - DLG_TOP - th) * g.top / std::max(1, (int)g.items.size() - vis);
            rect(W - 2, ty, 2, th, C(col::DIM));
        }
        return;
    }
    // a form
    auto rows = dlg_rows(g);
    int vis = (bottom - DLG_TOP - 2) / DLG_ROW;
    int sr = row_of(g, g.sel);
    if (sr < g.top) g.top = sr;
    if (sr >= g.top + vis) g.top = sr - vis + 1;
    for (int ri = g.top; ri < (int)rows.size() && ri < g.top + vis; ri++) {
        int y = DLG_TOP + 3 + (ri - g.top) * DLG_ROW;
        DRow r = rows[ri];
        const Field &f0 = g.f[r.a];
        if (f0.type == Field::BUTTON) {
            int n = r.b - r.a, bw = std::min(110, (W - 8 - (n - 1) * 4) / n);
            int tot = n * bw + (n - 1) * 4, x = (W - tot) / 2;
            for (int k = r.a; k < r.b; k++) {
                bool s = k == g.sel;
                const Field &f = g.f[k];
                round_rect(x, y, bw, 12, C(s ? col::ACCENT : col::MENU), C(s ? col::ACCENT : col::INPUT_EDGE));
                text_center(x + bw / 2, y + 9, fit(f.label.c_str(), bw - 4, gfx::S), C(s ? col::SEL_TEXT : f.enabled ? col::TEXT : col::DISABLED), gfx::S);
                x += bw + 4;
            }
            continue;
        }
        const Field &f = f0;
        bool s = r.a == g.sel;
        switch (f.type) {
            case Field::SEP: hline(4, y + 6, W - 8, C(col::SEP)); break;
            case Field::LABEL: text(5, y + 9, f.label.c_str(), C(col::TEXT), gfx::S, W - 10); break;
            case Field::CHECK: {
                round_rect(5, y + 1, 10, 10, C(col::INPUT), C(s ? col::ACCENT : col::INPUT_EDGE));
                if (*f.flag) text(6, y + 10, SYM_CHECK, C(col::ACCENT), gfx::S);
                text(20, y + 9, f.label.c_str(), C(s ? col::ACCENT : col::TEXT), gfx::S, W - 24);
                break;
            }
            case Field::TEXT: {
                text(5, y + 9, f.label.c_str(), C(s ? col::ACCENT : col::TEXT), gfx::S, 70);
                int vx = 78, vw = W - vx - 4;
                round_rect(vx, y, vw, 12, C(col::INPUT), C(s ? col::ACCENT : col::INPUT_EDGE));
                const std::string &t = *f.str;
                int caret = s ? (g.caret < 0 ? (int)t.size() : std::min(g.caret, (int)t.size())) : (int)t.size();
                // scroll the text so the caret shows
                int start = 0;
                while (start < caret && textn_w(t.c_str() + start, caret - start, gfx::S) > vw - 8) start++;
                clip(vx + 1, y, vw - 2, 12);
                text(vx + 3, y + 9, t.c_str() + start, C(col::TEXT), gfx::S);
                if (s) vline(vx + 3 + textn_w(t.c_str() + start, caret - start, gfx::S), y + 2, 8, C(col::TEXT));
                clip(0, 0, W, H);
                break;
            }
            case Field::NUM: case Field::CHOICE: {
                text(5, y + 9, f.label.c_str(), C(s ? col::ACCENT : col::TEXT), gfx::S, 100);
                int vx = 108, vw = W - vx - 4;
                round_rect(vx, y, vw, 12, C(col::INPUT), C(s ? col::ACCENT : col::INPUT_EDGE));
                text_center(vx + vw / 2, y + 9, fit(field_value(f).c_str(), vw - 20, gfx::S), C(f.enabled ? col::TEXT : col::DISABLED), gfx::S);
                text(vx + 2, y + 9, SYM_LEFT, C(s ? col::ACCENT : col::DIM), gfx::S);
                text_right(vx + vw - 2, y + 9, SYM_RIGHT, C(s ? col::ACCENT : col::DIM), gfx::S);
                break;
            }
            default: break;
        }
    }
}

// ================================================================ the whole screen
void ui_draw()
{
    clear(C(col::BG));
    if (!A.dlg.empty()) { draw_dialog(A.dlg.back()); return; }
    draw_menubar();
    draw_toolbars();
    draw_deck();
    draw_status();
    if (A.focus == F_MENU && A.menu >= 0) {
        int w = 0;
        const MItem *m = MENUS[A.menu].items;
        draw_dropdown(m, menu_x[A.menu], MENU_H, A.menu_sel, A.sub < 0, &w);
        if (A.sub >= 0 && m[A.sub].sub) {
            int x = std::min(menu_x[A.menu], W - 1 - w) + w - 8;
            int sw = dropdown_w(m[A.sub].sub);
            if (x + sw > W) x = std::max(0, std::min(menu_x[A.menu], W - 1 - w) - sw + 8);
            draw_dropdown(m[A.sub].sub, x, MENU_H + item_y(m, A.sub) + 4, A.sub_sel, true, nullptr);
        }
    }
}

// ================================================================ keys outside the document
static bool is_up(const Event &e, bool plain_ok) { return e.key == K_SEMI && (e.fn || plain_ok); }
static bool is_down(const Event &e, bool plain_ok) { return e.key == K_DOT && (e.fn || plain_ok); }
static bool is_left(const Event &e, bool plain_ok) { return e.key == K_COMMA && (e.fn || plain_ok); }
static bool is_right(const Event &e, bool plain_ok) { return e.key == K_SLASH && (e.fn || plain_ok); }
static bool is_esc(const Event &e) { return e.key == K_GRAVE && !e.fn; }

void open_menu(int m)
{
    A.focus = F_MENU;
    A.menu = (m + NMENUS) % NMENUS;
    A.menu_sel = 0;
    while (A.menu_sel < count_items(MENUS[A.menu].items) - 1 && MENUS[A.menu].items[A.menu_sel].label[0] == '-') A.menu_sel++;
    A.sub = -1;
    A.ui_dirty = true;
}
static void close_menu() { A.focus = F_DOC; A.menu = -1; A.sub = -1; A.ui_dirty = true; }
static void step_sel(const MItem *m, int *sel, int dir)
{
    int n = count_items(m);
    for (int k = 0; k < n; k++) {
        *sel = (*sel + dir + n) % n;
        if (m[*sel].label[0] != '-') break;
    }
}
static void activate(const MItem &it)
{
    if (!item_enabled(it)) return;
    close_menu();
    if (it.fn) it.fn();
    A.view_dirty = true;
}
static bool menu_key(const Event &e)
{
    const MItem *m = MENUS[A.menu].items;
    bool in_sub = A.sub >= 0;
    const MItem *cur = in_sub ? m[A.sub].sub : m;
    int &sel = in_sub ? A.sub_sel : A.menu_sel;
    if (is_esc(e) || e.key == K_OPT) {
        if (in_sub) A.sub = -1;
        else close_menu();
        return true;
    }
    if (is_up(e, true)) { step_sel(cur, &sel, -1); return true; }
    if (is_down(e, true)) { step_sel(cur, &sel, 1); return true; }
    if (is_left(e, true)) { if (in_sub) A.sub = -1; else open_menu(A.menu - 1); return true; }
    if (is_right(e, true)) {
        if (!in_sub && cur[sel].sub) { A.sub = sel; A.sub_sel = 0; while (cur[sel].sub[A.sub_sel].label[0] == '-') A.sub_sel++; }
        else open_menu(A.menu + 1);
        return true;
    }
    if (e.key == K_TAB) { open_menu(A.menu + (e.shift ? -1 : 1)); return true; }
    if (e.key == K_ENTER) {
        const MItem &it = cur[sel];
        if (it.sub) { A.sub = sel; A.sub_sel = 0; while (it.sub[A.sub_sel].label[0] == '-') A.sub_sel++; return true; }
        activate(it);
        return true;
    }
    if (e.ch) {   // the item's key letter
        char c = (char)tolower((unsigned char)e.ch);
        for (int i = 0; cur[i].label; i++)
            if (mnemonic(cur[i].label) == c && item_enabled(cur[i])) {
                if (cur[i].sub) { A.sub = i; A.sub_sel = 0; while (cur[i].sub[A.sub_sel].label[0] == '-') A.sub_sel++; return true; }
                activate(cur[i]);
                return true;
            }
        // on the bar: a menu by its first letter
        for (int i = 0; i < NMENUS; i++)
            if (tolower((unsigned char)MENUS[i].title[0]) == c && !in_sub) { open_menu(i); return true; }
    }
    return true;
}

void deck_show(Deck d, bool focus)
{
    if (A.deck != d) { A.deck_sel = 0; A.deck_top = 0; }
    A.deck = d;
    if (focus) A.focus = F_DECK;
    if (d == D_FIND) { A.deck_sel = A.find_field; update_marks(); }
    A.ui_dirty = true;
    A.view_dirty = true;
}
static int to_tw(int v) { return v; }
static void deck_adjust(int dir)
{
    Doc &d = A.doc;
    int row = A.deck_sel;
    ParaFmt pf = d.para_fmt(d.P[d.cur.p]);
    int step = A.inches ? 72 : 57;   // 0.05" / 0.1 cm
    switch (A.deck) {
        case D_PROPS:
            switch (row) {
                case 0: cmd_font((A.doc.char_at(d.cur).fam + dir + 3) % 3); break;
                case 1: { int s = A.doc.char_at(d.cur).size; cmd_size(s + dir * 2); break; }
                case 2: cmd_align((pf.align + dir + 4) % 4); break;
                case 3: d.set_para([&](ParaAttr &p) { p.mask |= PA_BEFORE; p.before = (int16_t)std::max(0, pf.before + dir * step); }); doc_changed(); break;
                case 4: d.set_para([&](ParaAttr &p) { p.mask |= PA_AFTER; p.after = (int16_t)std::max(0, pf.after + dir * step); }); doc_changed(); break;
                case 5: { static const int L[] = {100, 115, 150, 200}; int k = 0; for (int i = 0; i < 4; i++) if (L[i] <= pf.line) k = i; k = std::max(0, std::min(3, k + dir)); cmd_line_spacing(L[k]); break; }
                case 6: d.set_para([&](ParaAttr &p) { p.mask |= PA_INDL; p.ind_l = (int16_t)std::max(0, pf.ind_l + dir * step); }); doc_changed(); break;
                case 7: d.set_para([&](ParaAttr &p) { p.mask |= PA_INDR; p.ind_r = (int16_t)std::max(0, pf.ind_r + dir * step); }); doc_changed(); break;
                case 8: d.set_para([&](ParaAttr &p) { p.mask |= PA_INDF; p.ind_f = (int16_t)(pf.ind_f + dir * step); }); doc_changed(); break;
                case 9: { int k = (pf.list + dir + 3) % 3; d.set_para([k](ParaAttr &p) { p.mask |= PA_LIST; p.list = (uint8_t)k; }); doc_changed(); break; }
                case 10: if (pf.list) cmd_indent(dir); break;
            }
            break;
        case D_PAGE: {
            Page p = d.page;
            int fmt = page_format(p);
            bool land = p.w > p.h;
            switch (row) {
                case 0: fmt = (fmt + dir + 4) % 4; p.w = land ? PAGE_H[fmt] : PAGE_W[fmt]; p.h = land ? PAGE_W[fmt] : PAGE_H[fmt]; break;
                case 1: std::swap(p.w, p.h); break;
                case 2: p.ml = std::max(0, p.ml + dir * step); break;
                case 3: p.mr = std::max(0, p.mr + dir * step); break;
                case 4: p.mt = std::max(0, p.mt + dir * step); break;
                case 5: p.mb = std::max(0, p.mb + dir * step); break;
                case 6: p.header = !p.header; break;
                case 8: p.footer = !p.footer; break;
                default: return;
            }
            d.set_page(p);
            doc_changed();
            break;
        }
        case D_FIND:
            if (row == 2) { A.mcase = !A.mcase; update_marks(); }
            if (row == 3) { A.words = !A.words; update_marks(); }
            break;
        default: break;
    }
    (void)to_tw;
}
static bool deck_key(const Event &e)
{
    std::vector<Row> rows = deck_rows();
    int n = (int)rows.size();
    bool input = A.deck == D_FIND && (A.deck_sel == 0 || A.deck_sel == 1);
    if (is_esc(e)) { A.focus = F_DOC; A.view_dirty = true; return true; }
    if (is_up(e, !input) || (e.key == K_TAB && e.shift)) { A.deck_sel = (A.deck_sel + n - 1) % std::max(1, n); if (A.deck == D_FIND) A.find_field = A.deck_sel; return true; }
    if (is_down(e, !input) || e.key == K_TAB) { A.deck_sel = (A.deck_sel + 1) % std::max(1, n); if (A.deck == D_FIND) A.find_field = A.deck_sel; return true; }
    if (e.alt && e.key >= K_1 && e.key <= K_5) { deck_show((Deck)(e.key - K_1), true); return true; }
    if (input) {
        std::string &s = A.deck_sel == 0 ? A.find : A.repl;
        if (e.key == K_ENTER) { if (A.deck_sel == 0) cmd_find_next(!e.shift); else cmd_replace_one(); return true; }
        if (e.key == K_BS) { if (!s.empty()) s.pop_back(); if (A.deck_sel == 0) update_marks(); return true; }
        if (e.ch && !e.ctrl && !e.alt) { s += e.ch; if (A.deck_sel == 0) update_marks(); return true; }
        if (e.ctrl) return false;   // Ctrl+S and the rest still work
        return true;
    }
    if (is_left(e, true)) { deck_adjust(-1); return true; }
    if (is_right(e, true)) { deck_adjust(1); return true; }
    if (e.key == K_ENTER || e.key == K_SPACE) {
        int r = A.deck_sel;
        switch (A.deck) {
            case D_STYLES: {
                int s = 0, k = 0;
                for (int i = 0; i < S_COUNT; i++) {
                    if (i == S_HEADER || i == S_FOOTER || i == S_TABLE) continue;
                    if (k++ == r) { s = i; break; }
                }
                cmd_style(s);
                return true;
            }
            case D_NAV:
                if (r < (int)s_nav.size()) {
                    A.doc.cur = A.doc.anchor = Pos{s_nav[r], 0};
                    A.focus = F_DOC;
                    mark_view();
                }
                return true;
            case D_PAGE:
                if (r == 7) dlg_input("Header", "Text (# = page no.)", A.doc.page.header_t, [](const std::string &s) { Page p = A.doc.page; p.header = true; p.header_t = s; A.doc.set_page(p); doc_changed(); });
                else if (r == 9) dlg_input("Footer", "Text (# = page no.)", A.doc.page.footer_t, [](const std::string &s) { Page p = A.doc.page; p.footer = true; p.footer_t = s; A.doc.set_page(p); doc_changed(); });
                else if (r == 10) { Page p = A.doc.page; p.footer = true; p.footer_t = "Page \x01 of \x02"; A.doc.set_page(p); doc_changed(); }
                else if (r == 6 || r == 8) deck_adjust(1);
                else dlg_page();
                return true;
            case D_PROPS:
                if (r <= 1) dlg_character();
                else dlg_paragraph();
                return true;
            case D_FIND:
                if (r == 2 || r == 3) deck_adjust(1);
                else if (r == 4) cmd_find_next(true);
                else if (r == 5) cmd_find_next(false);
                else if (r == 6) cmd_replace_one();
                else if (r == 7) cmd_replace_all();
                return true;
            default: return true;
        }
    }
    if (e.ctrl || e.alt) return false;
    return true;
}

// ---- dialogs
void dlg_push(const Dialog &d)
{
    A.dlg.push_back(d);
    Dialog &g = A.dlg.back();
    if (!g.list) {
        while (g.sel < (int)g.f.size() && !selectable(g.f[g.sel])) g.sel++;
        if (g.sel >= (int)g.f.size()) g.sel = 0;
        g.caret = -1;
    }
    A.ui_dirty = true;
}
void dlg_pop()
{
    if (A.dlg.empty()) return;
    auto cl = A.dlg.back().on_close;
    A.dlg.pop_back();
    A.ui_dirty = true;
    A.view_dirty = true;
    if (cl) cl();
}
Dialog *dlg_top() { return A.dlg.empty() ? nullptr : &A.dlg.back(); }
static void form_move(Dialog &g, int dir)
{
    int n = (int)g.f.size();
    for (int k = 0; k < n; k++) {
        g.sel = (g.sel + dir + n) % n;
        if (selectable(g.f[g.sel])) break;
    }
    g.caret = -1;
}
static void form_row_move(Dialog &g, int dir)
{
    auto rows = dlg_rows(g);
    int r = row_of(g, g.sel);
    for (int k = 0; k < (int)rows.size(); k++) {
        r = (r + dir + (int)rows.size()) % (int)rows.size();
        if (selectable(g.f[rows[r].a])) { g.sel = rows[r].a; g.caret = -1; return; }
    }
}
static void press_default(Dialog &g)
{
    for (auto &f : g.f) if (f.type == Field::BUTTON && f.enabled && f.press) { auto p = f.press; p(); return; }
}
static bool dialog_key(const Event &e)
{
    Dialog &g = A.dlg.back();
    if (g.keys && g.keys(e)) return true;
    if (A.dlg.empty()) return true;
    Dialog &d = A.dlg.back();
    if (is_esc(e)) { dlg_pop(); return true; }
    if (d.list) {
        int n = (int)d.items.size();
        if (n == 0) return true;
        int step = d.grid ? d.cols : 1;
        if (is_up(e, true)) { d.sel = std::max(0, d.sel - step); return true; }
        if (is_down(e, true)) { d.sel = std::min(n - 1, d.sel + step); return true; }
        if (d.grid && is_left(e, true)) { d.sel = std::max(0, d.sel - 1); return true; }
        if (d.grid && is_right(e, true)) { d.sel = std::min(n - 1, d.sel + 1); return true; }
        if (e.fn && e.key == K_LBRACKET) { d.sel = std::max(0, d.sel - 8 * step); return true; }
        if (e.fn && e.key == K_RBRACKET) { d.sel = std::min(n - 1, d.sel + 8 * step); return true; }
        if (e.key == K_ENTER || (e.key == K_SPACE && d.grid)) { if (d.chosen) { auto c = d.chosen; c(d.sel); } return true; }
        if (e.ch && !d.grid) {   // jump by the first letter
            char c = (char)tolower((unsigned char)e.ch);
            for (int k = 1; k <= n; k++) {
                int i = (d.sel + k) % n;
                if (!d.items[i].label.empty() && tolower((unsigned char)d.items[i].label[0]) == c) { d.sel = i; break; }
            }
        }
        return true;
    }
    if (d.f.empty()) return true;
    Field &f = d.f[d.sel];
    bool text = f.type == Field::TEXT;
    if (is_up(e, !text) || (e.key == K_TAB && e.shift)) { if (e.key == K_TAB) form_move(d, -1); else form_row_move(d, -1); return true; }
    if (is_down(e, !text) || e.key == K_TAB) { if (e.key == K_TAB) form_move(d, 1); else form_row_move(d, 1); return true; }
    if (text) {
        std::string &s = *f.str;
        int &c = d.caret;
        if (c < 0 || c > (int)s.size()) c = (int)s.size();
        if (is_left(e, false)) { if (c > 0) c--; return true; }
        if (is_right(e, false)) { if (c < (int)s.size()) c++; return true; }
        if (e.fn && e.key == K_MINUS) { c = 0; return true; }
        if (e.fn && e.key == K_EQUAL) { c = (int)s.size(); return true; }
        if (e.key == K_BS) { if (e.fn) { if (c < (int)s.size()) s.erase(c, 1); } else if (c > 0) { s.erase(c - 1, 1); c--; } return true; }
        if (e.key == K_ENTER) { press_default(d); return true; }
        if (e.ch && !e.ctrl && !e.alt && s.size() < 200) { s.insert(s.begin() + c, e.ch); c++; if (f.press) f.press(); return true; }
        return true;
    }
    if (f.type == Field::BUTTON) {
        auto rows = dlg_rows(d);
        DRow r = rows[row_of(d, d.sel)];
        if (is_left(e, true)) { if (d.sel > r.a) d.sel--; return true; }
        if (is_right(e, true)) { if (d.sel + 1 < r.b) d.sel++; return true; }
        if (e.key == K_ENTER || e.key == K_SPACE) { if (f.enabled && f.press) { auto p = f.press; p(); } return true; }
        return true;
    }
    if (f.type == Field::CHECK) {
        if (e.key == K_SPACE || is_left(e, true) || is_right(e, true)) { *f.flag = !*f.flag; if (f.press) f.press(); return true; }
        if (e.key == K_ENTER) { press_default(d); return true; }
        return true;
    }
    if (f.type == Field::NUM || f.type == Field::CHOICE) {
        int dir = is_left(e, true) ? -1 : is_right(e, true) ? 1 : 0;
        if (dir && f.enabled) {
            if (f.type == Field::NUM) *f.val = std::max(f.lo, std::min(f.hi, *f.val + dir * f.step));
            else { int n = (int)f.choices.size(); *f.val = (*f.val + dir + n) % std::max(1, n); }
            if (f.press) f.press();
            return true;
        }
        if (e.key == K_ENTER) { press_default(d); return true; }
        if (f.type == Field::NUM && e.ch >= '0' && e.ch <= '9' && !f.show) { *f.val = std::max(f.lo, std::min(f.hi, *f.val * 10 + (e.ch - '0'))); return true; }
        if (f.type == Field::NUM && e.key == K_BS && !f.show) { *f.val = std::max(f.lo, *f.val / 10); return true; }
        return true;
    }
    return true;
}

bool ui_key(const Event &e)
{
    if (!A.dlg.empty()) return dialog_key(e);
    if (A.focus == F_MENU) return menu_key(e);
    if (A.focus == F_DECK) return deck_key(e);
    return false;
}

// ================================================================ the dialogs
static Field F_label(const std::string &s) { Field f; f.type = Field::LABEL; f.label = s; return f; }
static Field F_sep() { Field f; f.type = Field::SEP; return f; }
static Field F_button(const std::string &s, std::function<void()> p) { Field f; f.type = Field::BUTTON; f.label = s; f.press = p; return f; }
static Field F_check(const std::string &s, bool *b) { Field f; f.type = Field::CHECK; f.label = s; f.flag = b; return f; }
static Field F_text(const std::string &s, std::string *t) { Field f; f.type = Field::TEXT; f.label = s; f.str = t; return f; }
static Field F_choice(const std::string &s, int *v, std::vector<std::string> c) { Field f; f.type = Field::CHOICE; f.label = s; f.val = v; f.choices = c; return f; }
static Field F_num(const std::string &s, int *v, int lo, int hi, int step, std::function<std::string(int)> show = nullptr)
{
    Field f; f.type = Field::NUM; f.label = s; f.val = v; f.lo = lo; f.hi = hi; f.step = step; f.show = show; return f;
}
static std::vector<std::string> wrap(const std::string &s, int w, int font)
{
    std::vector<std::string> out;
    std::string line;
    size_t i = 0;
    while (i <= s.size()) {
        size_t e = s.find(' ', i);
        if (e == std::string::npos) e = s.size();
        std::string word = s.substr(i, e - i);
        std::string t = line.empty() ? word : line + " " + word;
        if (text_w(t.c_str(), font) > w && !line.empty()) { out.push_back(line); line = word; }
        else line = t;
        i = e + 1;
    }
    if (!line.empty()) out.push_back(line);
    return out;
}
void dlg_ask(const std::string &title, const std::string &msg, std::vector<std::string> buttons, std::function<void(int)> done)
{
    Dialog g;
    g.title = title;
    for (auto &l : wrap(msg, W - 12, gfx::S)) g.f.push_back(F_label(l));
    g.f.push_back(F_sep());
    for (int i = 0; i < (int)buttons.size(); i++) g.f.push_back(F_button(buttons[i], [done, i]() { dlg_pop(); done(i); }));
    g.on_close = nullptr;
    dlg_push(g);
}
void dlg_input(const std::string &title, const std::string &label, const std::string &init, std::function<void(const std::string &)> done)
{
    auto s = std::make_shared<std::string>(init);
    for (auto &c : *s) if (c == 1) c = '#'; else if (c == 2) c = '*';
    Dialog g;
    g.title = title;
    g.f.push_back(F_text(label, s.get()));
    if (title == "Header" || title == "Footer") g.f.push_back(F_label("# is the page number, * the page count"));
    g.f.push_back(F_sep());
    g.f.push_back(F_button("OK", [s, done]() {
        std::string v = *s;
        for (auto &c : v) if (c == '#') c = 1; else if (c == '*') c = 2;
        dlg_pop();
        done(v);
    }));
    g.f.push_back(F_button("Cancel", []() { dlg_pop(); }));
    g.on_close = [s]() {};
    dlg_push(g);
}
// lengths in a dialog: twips, shown in cm or inches, stepped by 0.1 cm / 0.05"
static std::function<std::string(int)> show_len() { return [](int v) { return fmt_len(v); }; }
static int len_step() { return A.inches ? 72 : 57; }

static const struct { const char *name; uint32_t c; } PALETTE[] = {
    {"Black", 0x000000}, {"Dark Gray 2", 0x666666}, {"Gray", 0x999999}, {"Dark Red 2", 0xC9211E}, {"Red", 0xFF0000}, {"Orange", 0xFF8000},
    {"Gold", 0xFFBF00}, {"Yellow", 0xFFFF00}, {"Lime", 0x81D41A}, {"Green", 0x00A933}, {"Teal", 0x158466}, {"Light Blue 2", 0x729FCF},
    {"Blue", 0x2A6099}, {"Dark Blue 2", 0x1E4A78}, {"Indigo", 0x55308D}, {"Purple", 0x780373}, {"Magenta", 0xBF0041}, {"Brick", 0x8D281E},
    {"Light Yellow 3", 0xFFFFA6}, {"Light Green 3", 0xDDE8CB}, {"Light Blue 3", 0xDEE6EF}, {"Light Gray 4", 0xEEEEEE},
};
static const int NPAL = sizeof PALETTE / sizeof PALETTE[0];
static int pal_index(uint32_t c) { for (int i = 0; i < NPAL; i++) if (PALETTE[i].c == c) return i; return -1; }

void dlg_character()
{
    Doc &d = A.doc;
    CharFmt f = d.has_sel() ? d.char_fmt(d.P[d.sel_a().p], d.P[d.sel_a().p].attr_at(d.sel_a().o)) : d.char_at(d.cur);
    struct S { int fam, style, size, under, pos, color, hilite; bool strike, caps; CharFmt orig; };
    auto s = std::make_shared<S>();
    s->fam = f.fam; s->style = (f.bold ? 1 : 0) + (f.italic ? 2 : 0); s->size = f.size; s->under = f.under; s->pos = f.pos;
    s->strike = f.strike; s->caps = f.caps;
    s->color = (f.color & 0xFFFFFF) == 0 ? 0 : std::max(0, pal_index(f.color) + 1);
    s->hilite = f.hilite < 0 ? 0 : std::max(0, pal_index((uint32_t)f.hilite) + 1);
    s->orig = f;
    std::vector<std::string> cols = {"Automatic"}, hil = {"None"};
    for (int i = 0; i < NPAL; i++) { cols.push_back(PALETTE[i].name); hil.push_back(PALETTE[i].name); }
    Dialog g;
    g.title = "Character";
    g.f.push_back(F_choice("Family", &s->fam, {FAM_NAME[0], FAM_NAME[1], FAM_NAME[2]}));
    g.f.push_back(F_choice("Style", &s->style, {"Regular", "Bold", "Italic", "Bold Italic"}));
    g.f.push_back(F_num("Size", &s->size, 2, 400, 1, [](int v) { char b[16]; snprintf(b, sizeof b, v % 2 ? "%d.5 pt" : "%d pt", v / 2); return std::string(b); }));
    g.f.push_back(F_choice("Font color", &s->color, cols));
    g.f.push_back(F_choice("Highlighting", &s->hilite, hil));
    g.f.push_back(F_choice("Underlining", &s->under, {"(Without)", "Single", "Double"}));
    g.f.push_back(F_check("Strikethrough", &s->strike));
    g.f.push_back(F_choice("Position", &s->pos, {"Normal", "Superscript", "Subscript"}));
    g.f.push_back(F_check("All capitals", &s->caps));
    g.f.push_back(F_sep());
    g.f.push_back(F_button("OK", [s]() {
        S v = *s;
        CharFmt o = v.orig;
        dlg_pop();
        A.doc.set_char_sel([v, o](CharAttr &c) {
            if (v.fam != o.fam) { c.mask |= CA_FAM; c.fam = (uint8_t)v.fam; }
            bool b = v.style & 1, it = (v.style & 2) != 0;
            if (b != o.bold) { c.mask |= CA_BOLD; c.bold = b; }
            if (it != o.italic) { c.mask |= CA_ITALIC; c.italic = it; }
            if (v.size != o.size) { c.mask |= CA_SIZE; c.size = (uint16_t)v.size; }
            if (v.under != o.under) { c.mask |= CA_UNDER; c.under = (uint8_t)v.under; }
            if (v.strike != o.strike) { c.mask |= CA_STRIKE; c.strike = v.strike; }
            if (v.pos != o.pos) { c.mask |= CA_POS; c.pos = (uint8_t)v.pos; }
            if (v.caps != (o.caps != 0)) { c.mask |= CA_CAPS; c.caps = v.caps; }
            uint32_t nc = v.color ? PALETTE[v.color - 1].c : 0;
            if (nc != (o.color & 0xFFFFFF)) { if (v.color) { c.mask |= CA_COLOR; c.color = nc; } else c.mask &= ~CA_COLOR; }
            int32_t nh = v.hilite ? (int32_t)PALETTE[v.hilite - 1].c : -1;
            if (nh != o.hilite) { if (v.hilite) { c.mask |= CA_HILITE; c.hilite = (uint32_t)nh; } else c.mask &= ~CA_HILITE; }
        });
        doc_changed();
    }));
    g.f.push_back(F_button("Cancel", []() { dlg_pop(); }));
    g.hint = "Fn+; . move  Fn+, / change  Enter OK";
    dlg_push(g);
}
void dlg_paragraph()
{
    Doc &d = A.doc;
    ParaFmt pf = d.para_fmt(d.P[d.cur.p]);
    struct S { int il, ir, ifl, before, after, line, align; bool brk, keep; ParaFmt o; };
    auto s = std::make_shared<S>();
    s->il = pf.ind_l; s->ir = pf.ind_r; s->ifl = pf.ind_f; s->before = pf.before; s->after = pf.after; s->align = pf.align;
    s->line = pf.line; s->brk = pf.brk; s->keep = pf.keep; s->o = pf;
    Dialog g;
    g.title = "Paragraph";
    g.f.push_back(F_num("Before text", &s->il, 0, 20000, len_step(), show_len()));
    g.f.push_back(F_num("After text", &s->ir, 0, 20000, len_step(), show_len()));
    g.f.push_back(F_num("First line", &s->ifl, -10000, 10000, len_step(), show_len()));
    g.f.push_back(F_num("Above paragraph", &s->before, 0, 20000, len_step(), show_len()));
    g.f.push_back(F_num("Below paragraph", &s->after, 0, 20000, len_step(), show_len()));
    g.f.push_back(F_num("Line spacing", &s->line, 50, 400, 5, [](int v) { char b[16]; snprintf(b, sizeof b, v == 100 ? "Single" : v == 150 ? "1.5 Lines" : v == 200 ? "Double" : "%d%%", v); return std::string(b); }));
    g.f.push_back(F_choice("Alignment", &s->align, {"Left", "Centered", "Right", "Justified"}));
    g.f.push_back(F_check("Page break before", &s->brk));
    g.f.push_back(F_check("Keep with next paragraph", &s->keep));
    g.f.push_back(F_sep());
    g.f.push_back(F_button("OK", [s]() {
        S v = *s;
        dlg_pop();
        A.doc.set_para([v](ParaAttr &p) {
            const ParaFmt &o = v.o;
            if (v.il != o.ind_l) { p.mask |= PA_INDL; p.ind_l = (int16_t)v.il; }
            if (v.ir != o.ind_r) { p.mask |= PA_INDR; p.ind_r = (int16_t)v.ir; }
            if (v.ifl != o.ind_f) { p.mask |= PA_INDF; p.ind_f = (int16_t)v.ifl; }
            if (v.before != o.before) { p.mask |= PA_BEFORE; p.before = (int16_t)v.before; }
            if (v.after != o.after) { p.mask |= PA_AFTER; p.after = (int16_t)v.after; }
            if (v.line != o.line) { p.mask |= PA_LINE; p.line = (uint16_t)v.line; }
            if (v.align != o.align) { p.mask |= PA_ALIGN; p.align = (uint8_t)v.align; }
            if (v.brk != o.brk) { p.mask |= PA_BREAK; p.brk = v.brk; }
            if (v.keep != o.keep) { p.mask |= PA_KEEP; p.keep = v.keep; }
        });
        doc_changed();
    }));
    g.f.push_back(F_button("Cancel", []() { dlg_pop(); }));
    g.hint = "Fn+; . move  Fn+, / change  Enter OK";
    dlg_push(g);
}
void dlg_page()
{
    const Page &p = A.doc.page;
    struct S { int fmt, land, ml, mr, mt, mb, hal, fal; bool header, footer; std::string ht, ft; };
    auto s = std::make_shared<S>();
    s->fmt = std::max(0, page_format(p)); s->land = p.w > p.h;
    s->ml = p.ml; s->mr = p.mr; s->mt = p.mt; s->mb = p.mb;
    s->header = p.header; s->footer = p.footer; s->ht = p.header_t; s->ft = p.footer_t; s->hal = p.header_al; s->fal = p.footer_al;
    for (auto *t : {&s->ht, &s->ft}) for (auto &c : *t) if (c == 1) c = '#'; else if (c == 2) c = '*';
    Dialog g;
    g.title = "Page Style";
    g.f.push_back(F_choice("Format", &s->fmt, {"A4", "A5", "Letter", "Legal"}));
    g.f.push_back(F_choice("Orientation", &s->land, {"Portrait", "Landscape"}));
    g.f.push_back(F_num("Left margin", &s->ml, 0, 8000, len_step(), show_len()));
    g.f.push_back(F_num("Right margin", &s->mr, 0, 8000, len_step(), show_len()));
    g.f.push_back(F_num("Top margin", &s->mt, 0, 8000, len_step(), show_len()));
    g.f.push_back(F_num("Bottom margin", &s->mb, 0, 8000, len_step(), show_len()));
    g.f.push_back(F_check("Header", &s->header));
    g.f.push_back(F_text("Header text", &s->ht));
    g.f.push_back(F_choice("Header align", &s->hal, {"Left", "Centered", "Right"}));
    g.f.push_back(F_check("Footer", &s->footer));
    g.f.push_back(F_text("Footer text", &s->ft));
    g.f.push_back(F_choice("Footer align", &s->fal, {"Left", "Centered", "Right"}));
    g.f.push_back(F_label("# is the page number, * the count"));
    g.f.push_back(F_sep());
    g.f.push_back(F_button("OK", [s]() {
        S v = *s;
        dlg_pop();
        Page p = A.doc.page;
        int w = PAGE_W[v.fmt], h = PAGE_H[v.fmt];
        p.w = v.land ? h : w; p.h = v.land ? w : h;
        p.ml = v.ml; p.mr = v.mr; p.mt = v.mt; p.mb = v.mb;
        p.header = v.header; p.footer = v.footer;
        for (auto *t : {&v.ht, &v.ft}) for (auto &c : *t) if (c == '#') c = 1; else if (c == '*') c = 2;
        p.header_t = v.ht; p.footer_t = v.ft; p.header_al = (uint8_t)v.hal; p.footer_al = (uint8_t)v.fal;
        A.doc.set_page(p);
        doc_changed();
    }));
    g.f.push_back(F_button("Cancel", []() { dlg_pop(); }));
    dlg_push(g);
}
void dlg_table()
{
    if (A.doc.P[A.doc.cur.p].tbl) { notify("Already in a table", 1); return; }
    struct S { int cols = 2, rows = 2; };
    auto s = std::make_shared<S>();
    Dialog g;
    g.title = "Insert Table";
    g.f.push_back(F_num("Columns", &s->cols, 1, 20, 1));
    g.f.push_back(F_num("Rows", &s->rows, 1, 200, 1));
    g.f.push_back(F_label("Tab moves to the next cell"));
    g.f.push_back(F_sep());
    g.f.push_back(F_button("Insert", [s]() { int r = s->rows, c = s->cols; dlg_pop(); cmd_table_insert(r, c); }));
    g.f.push_back(F_button("Cancel", []() { dlg_pop(); }));
    dlg_push(g);
}
static const char *char_name(uint8_t c)
{
    switch (c) {
        case 0x80: return "Euro sign"; case 0x85: return "Horizontal ellipsis"; case 0x86: return "Dagger"; case 0x87: return "Double dagger";
        case 0x91: return "Left single quotation mark"; case 0x92: return "Right single quotation mark"; case 0x93: return "Left double quotation mark";
        case 0x94: return "Right double quotation mark"; case 0x95: return "Bullet"; case 0x96: return "En dash"; case 0x97: return "Em dash";
        case 0x99: return "Trade mark sign"; case 0xA0: return "No-break space"; case 0xA2: return "Cent sign"; case 0xA3: return "Pound sign";
        case 0xA5: return "Yen sign"; case 0xA7: return "Section sign"; case 0xA9: return "Copyright sign"; case 0xAB: return "Left-pointing double angle quotation mark";
        case 0xAE: return "Registered sign"; case 0xB0: return "Degree sign"; case 0xB1: return "Plus-minus sign"; case 0xB5: return "Micro sign";
        case 0xB6: return "Pilcrow sign"; case 0xB7: return "Middle dot"; case 0xBB: return "Right-pointing double angle quotation mark";
        case 0xBC: return "Vulgar fraction one quarter"; case 0xBD: return "Vulgar fraction one half"; case 0xBE: return "Vulgar fraction three quarters";
        case 0xBF: return "Inverted question mark"; case 0xD7: return "Multiplication sign"; case 0xF7: return "Division sign"; case 0xDF: return "Latin small letter sharp s";
        case 0xA1: return "Inverted exclamation mark"; case 0xB2: return "Superscript two"; case 0xB3: return "Superscript three"; case 0xB9: return "Superscript one";
    }
    return nullptr;
}
void dlg_special()
{
    Dialog g;
    g.title = "Special Characters";
    g.list = true;
    g.grid = true;
    g.cols = 16;
    static const uint8_t SET[] = {0x80, 0x85, 0x86, 0x87, 0x89, 0x91, 0x92, 0x93, 0x94, 0x95, 0x96, 0x97, 0x99, 0x8B, 0x9B, 0x83};
    for (uint8_t c : SET) { ListItem it; it.label = std::string(1, (char)c); it.tag = c; g.items.push_back(it); }
    for (int c = 0xA1; c <= 0xFF; c++) { if (c == 0xAD) continue; ListItem it; it.label = std::string(1, (char)c); it.tag = c; g.items.push_back(it); }
    for (auto &it : g.items) {
        const char *n = char_name((uint8_t)it.tag);
        char b[80];
        snprintf(b, sizeof b, "U+%04X  %s", (unsigned)cp_to_uni((uint8_t)it.tag), n ? n : "");
        it.detail = b;
    }
    std::vector<int> tags;
    for (auto &it : g.items) tags.push_back(it.tag);
    g.chosen = [tags](int i) { if (i < 0 || i >= (int)tags.size()) return; uint8_t c = (uint8_t)tags[i]; dlg_pop(); cmd_insert_text(std::string(1, (char)c)); };
    g.hint = "Arrows (Fn) move, Enter inserts";
    dlg_push(g);
}
void dlg_word_count()
{
    Doc &d = A.doc;
    int w, c, cn, sw = 0, sc = 0, scn = 0;
    d.count(Pos{0, 0}, Pos{(int)d.P.size() - 1, (int)d.P.back().t.size()}, &w, &c, &cn);
    if (d.has_sel()) d.count(d.sel_a(), d.sel_b(), &sw, &sc, &scn);
    view_layout(d, A.view);
    Dialog g;
    g.title = "Word and Character Count";
    char b[96];
    g.f.push_back(F_label(d.has_sel() ? "                       Selection    Document" : "                                     Document"));
    if (d.has_sel()) {
        snprintf(b, sizeof b, "Words                %8d   %8d", sw, w); g.f.push_back(F_label(b));
        snprintf(b, sizeof b, "Characters           %8d   %8d", sc, c); g.f.push_back(F_label(b));
        snprintf(b, sizeof b, "Excluding spaces   %8d   %8d", scn, cn); g.f.push_back(F_label(b));
    } else {
        snprintf(b, sizeof b, "Words                              %8d", w); g.f.push_back(F_label(b));
        snprintf(b, sizeof b, "Characters                       %8d", c); g.f.push_back(F_label(b));
        snprintf(b, sizeof b, "Characters excluding spaces %8d", cn); g.f.push_back(F_label(b));
    }
    snprintf(b, sizeof b, "Paragraphs %d    Pages %d", (int)d.P.size(), d.F.web ? 0 : d.F.pages);
    g.f.push_back(F_label(d.F.web ? "Paragraphs " + std::to_string(d.P.size()) : std::string(b)));
    g.f.push_back(F_sep());
    g.f.push_back(F_button("Close", []() { dlg_pop(); }));
    dlg_push(g);
}
void dlg_properties()
{
    struct S { std::string title, subject, keywords, author; };
    auto s = std::make_shared<S>();
    Meta &m = A.doc.meta;
    s->title = m.title; s->subject = m.subject; s->keywords = m.keywords; s->author = m.author;
    Dialog g;
    g.title = "Properties of \"" + A.name + "\"";
    g.f.push_back(F_text("Title", &s->title));
    g.f.push_back(F_text("Subject", &s->subject));
    g.f.push_back(F_text("Keywords", &s->keywords));
    g.f.push_back(F_text("Author", &s->author));
    std::string where = A.path.empty() ? "(not saved yet)" : A.path.substr(std::min(A.path.size(), strlen(plat::root())));
    g.f.push_back(F_label("Location: " + where));
    g.f.push_back(F_sep());
    g.f.push_back(F_button("OK", [s]() {
        Meta &m = A.doc.meta;
        bool ch = m.title != s->title || m.subject != s->subject || m.keywords != s->keywords || m.author != s->author;
        m.title = s->title; m.subject = s->subject; m.keywords = s->keywords; m.author = s->author;
        if (ch) A.doc.dirty = true;
        dlg_pop();
    }));
    g.f.push_back(F_button("Cancel", []() { dlg_pop(); }));
    dlg_push(g);
}
void dlg_zoom()
{
    struct S { int mode, pct, layout; };
    auto s = std::make_shared<S>();
    s->layout = A.view.web ? 1 : 0;
    s->mode = A.view.web ? 0 : A.view.fit;
    s->pct = A.view.zoom;
    Dialog g;
    g.title = "Zoom & View Layout";
    g.f.push_back(F_choice("View layout", &s->layout, {"Normal (pages)", "Web (text wraps)"}));
    g.f.push_back(F_choice("Zoom factor", &s->mode, {"Variable", "Page width", "Whole page"}));
    g.f.push_back(F_num("Variable", &s->pct, 20, 400, 5, [](int v) { return std::to_string(v) + "%"; }));
    g.f.push_back(F_sep());
    g.f.push_back(F_button("OK", [s]() {
        S v = *s;
        dlg_pop();
        cmd_view_web(v.layout == 1);
        cmd_zoom(v.pct, v.layout == 1 ? 0 : v.mode);
    }));
    g.f.push_back(F_button("Cancel", []() { dlg_pop(); }));
    dlg_push(g);
}
void dlg_options()
{
    struct S { int autosave, bright, unit, layout; bool reopen, autoc, spell; };
    auto s = std::make_shared<S>();
    static const int AS[] = {0, 1, 2, 5, 10};
    s->autosave = 2;
    for (int i = 0; i < 5; i++) if (AS[i] == A.autosave) s->autosave = i;
    s->bright = A.bright; s->unit = A.inches; s->reopen = A.reopen; s->autoc = A.autocorrect; s->spell = A.autospell; s->layout = A.web_default ? 1 : 0;
    Dialog g;
    g.title = "Options - microDeck Writer";
    g.f.push_back(F_choice("Recovery copy", &s->autosave, {"Never", "Every minute", "Every 2 minutes", "Every 5 minutes", "Every 10 minutes"}));
    g.f.push_back(F_check("Open the last document at start", &s->reopen));
    g.f.push_back(F_check("AutoCorrect while typing", &s->autoc));
    g.f.push_back(F_check("Check spelling as you type", &s->spell));
    g.f.push_back(F_choice("Measurement unit", &s->unit, {"Centimetre", "Inch"}));
    g.f.push_back(F_choice("Start in", &s->layout, {"Normal view", "Web view"}));
    g.f.push_back(F_num("Core 2 brightness", &s->bright, 10, 100, 10, [](int v) { return std::to_string(v) + "%"; }));
    g.f.back().press = [s]() { uint8_t b = (uint8_t)(s->bright * 255 / 100); plat::send(W_BRIGHT, &b, 1); };
    g.f.push_back(F_sep());
    g.f.push_back(F_button("OK", [s]() {
        static const int AS2[] = {0, 1, 2, 5, 10};
        A.autosave = AS2[s->autosave]; A.bright = s->bright; A.inches = s->unit; A.reopen = s->reopen;
        A.autocorrect = s->autoc; A.autospell = s->spell; A.web_default = s->layout == 1;
        plat::brightness(A.bright);
        save_settings();
        dlg_pop();
        mark_view();
    }));
    g.f.push_back(F_button("Cancel", []() { uint8_t b = (uint8_t)(A.bright * 255 / 100); plat::send(W_BRIGHT, &b, 1); dlg_pop(); }));
    dlg_push(g);
}
void dlg_autocorrect()
{
    Dialog g;
    g.title = "AutoCorrect Options";
    g.f.push_back(F_check("While typing", &A.autocorrect));
    g.f.back().press = []() { save_settings(); };
    for (const char *l : {"Capitalize the first letter of sentences", "Correct TWo INitial CApitals, i -> I",
                          "Replace dashes, \"quotes\" and ... ", "(c) (r) (tm) 1/2 and common typos"})
        g.f.push_back(F_label(std::string("  \x95 ") + l));
    g.f.push_back(F_sep());
    g.f.push_back(F_button("Close", []() { dlg_pop(); }));
    dlg_push(g);
}
void dlg_about()
{
    Dialog g;
    g.title = "About microDeck Writer";
    for (const char *l : {"A word processor in the manner of LibreOffice Writer.", "Opens and saves .odt, .docx and .txt;",
                          "exports PDF and HTML.", "Fonts: Liberation (SIL OFL). Dictionary: SCOWL.",
                          "stb_truetype, miniz (public domain / MIT)."})
        g.f.push_back(F_label(l));
    char b[64];
    snprintf(b, sizeof b, "Free memory: %u KB", (unsigned)(plat::free_ram() / 1024));
    g.f.push_back(F_label(b));
    g.f.push_back(F_sep());
    g.f.push_back(F_button("Close", []() { dlg_pop(); }));
    dlg_push(g);
}
void dlg_keys()
{
    Dialog g;
    g.title = "Keyboard Shortcuts";
    g.list = true;
    static const char *K[][2] = {
        {"Menus", "Opt"}, {"Arrows", "Fn + ; . , /"}, {"Home / End", "Fn + - ="}, {"Page Up / Down", "Fn + [ ]"},
        {"Word left / right", "Ctrl+Fn + , /"}, {"Start / end of document", "Ctrl+Fn + - ="}, {"Select", "Aa + moving"},
        {"Delete forward", "Fn+Backspace"}, {"Esc", "`"}, {"New / Open / Save", "Ctrl+N O S"}, {"Save As", "Alt+S"},
        {"Export as PDF", "Ctrl+P"}, {"Undo / Redo", "Ctrl+Z Y"}, {"Cut / Copy / Paste", "Ctrl+X C V"}, {"Paste unformatted", "Alt+V"},
        {"Bold / Italic / Underline", "Ctrl+B I U"}, {"Double underline", "Ctrl+D"}, {"Strikethrough", "Alt+X"},
        {"Superscript / Subscript", "Alt+P  Alt+B"}, {"Bigger / smaller", "Ctrl+] ["}, {"Align L C R J", "Ctrl+L E R J"},
        {"Body Text / Headings", "Ctrl+0  Ctrl+1..4"}, {"Bullets / Numbers", "Alt+8  Alt+9"}, {"List level", "Tab / Aa+Tab"},
        {"Clear formatting", "Ctrl+M"}, {"Line break", "Aa+Enter"}, {"Page break", "Ctrl+Enter"}, {"Find / Replace", "Ctrl+F  Ctrl+H"},
        {"Go to page", "Ctrl+G"}, {"Spelling / suggestions", "Alt+7  Alt+Enter"}, {"Word count", "Alt+W"}, {"Insert table", "Alt+T"},
        {"Special character", "Alt+C"}, {"Style / Font / Size box", "Alt+Y F Z"}, {"Font color / Highlight", "Alt+R  Alt+H"},
        {"Formatting marks", "Alt+M"}, {"Normal / Web view", "Alt+L"}, {"Zoom", "Ctrl+= / Ctrl+-"}, {"Sidebar decks", "Alt+1..5"},
        {"On Core 2", "tap, double tap, hold + drag"}, {"Back to Home", "hold G0 2 s"},
    };
    for (auto &k : K) { ListItem it; it.label = k[0]; it.detail = k[1]; g.items.push_back(it); }
    g.chosen = [](int) {};
    dlg_push(g);
}
void dlg_goto()
{
    view_layout(A.doc, A.view);
    if (A.view.web) { notify("Pages show in the Normal view (Alt+L)", 1); }
    auto p = std::make_shared<int>(A.view.cur_page + 1);
    int pages = A.doc.F.pages;
    Dialog g;
    g.title = "Go to Page";
    g.f.push_back(F_num("Page", p.get(), 1, std::max(1, pages), 1));
    g.f.push_back(F_label("of " + std::to_string(pages)));
    g.f.push_back(F_sep());
    g.f.push_back(F_button("Go", [p]() { int v = *p; dlg_pop(); cmd_goto_page(v); }));
    g.f.push_back(F_button("Cancel", []() { dlg_pop(); }));
    dlg_push(g);
}
void dlg_recent()
{
    Dialog g;
    g.title = "Recent Documents";
    g.list = true;
    std::vector<std::string> paths;
    for (auto &r : A.recent) {
        ListItem it;
        size_t s = r.rfind('/');
        it.label = s == std::string::npos ? r : r.substr(s + 1);
        it.detail = r.substr(std::min(r.size(), strlen(plat::root())), s == std::string::npos ? 0 : s - std::min(r.size(), strlen(plat::root())));
        it.icon = 2;
        g.items.push_back(it);
        paths.push_back(r);
    }
    if (g.items.empty()) g.items.push_back({"(no recent documents)", "", 0, -1});
    g.chosen = [paths](int i) {
        if (i < 0 || i >= (int)paths.size()) return;
        std::string p = paths[i];
        dlg_pop();
        want_save_then([p]() { cmd_open_path(p); });
    };
    dlg_push(g);
}
void dlg_style_pick()
{
    Dialog g;
    g.title = "Paragraph Style";
    g.list = true;
    std::vector<int> ids;
    for (int s = 0; s < S_COUNT; s++) {
        if (s == S_HEADER || s == S_FOOTER) continue;
        ListItem it;
        it.label = STYLES[s].name;
        it.bold = STYLES[s].bold;
        if (A.doc.P[A.doc.cur.p].style == s) { it.icon = 3; g.sel = (int)g.items.size(); }
        g.items.push_back(it);
        ids.push_back(s);
    }
    g.chosen = [ids](int i) { int s = ids[i]; dlg_pop(); cmd_style(s); };
    dlg_push(g);
}
void dlg_font_pick()
{
    Dialog g;
    g.title = "Font Name";
    g.list = true;
    int fam = A.doc.char_at(A.doc.cur).fam;
    static const char *D[3] = {"Times-like (serif)", "Arial-like (sans)", "Courier-like (fixed)"};
    for (int i = 0; i < 3; i++) { ListItem it; it.label = FAM_NAME[i]; it.detail = D[i]; it.icon = i == fam ? 3 : 0; g.items.push_back(it); }
    g.sel = fam;
    g.chosen = [](int i) { dlg_pop(); cmd_font(i); };
    dlg_push(g);
}
void dlg_size_pick()
{
    Dialog g;
    g.title = "Font Size";
    g.list = true;
    static const int SZ[] = {12, 14, 16, 18, 20, 21, 22, 24, 26, 28, 32, 36, 40, 44, 48, 54, 56, 60, 72, 80, 96, 128, 144};
    int cur = A.doc.char_at(A.doc.cur).size;
    std::vector<int> v;
    for (int s : SZ) {
        ListItem it;
        char b[16];
        snprintf(b, sizeof b, s % 2 ? "%d.5 pt" : "%d pt", s / 2);
        it.label = b;
        if (s == cur) { it.icon = 3; g.sel = (int)g.items.size(); }
        g.items.push_back(it);
        v.push_back(s);
    }
    g.chosen = [v](int i) { int s = v[i]; dlg_pop(); cmd_size(s); };
    dlg_push(g);
}
void dlg_color_pick(bool hilite)
{
    Dialog g;
    g.title = hilite ? "Character Highlighting Color" : "Font Color";
    g.list = true;
    std::vector<int> v;
    ListItem none;
    none.label = hilite ? "No Fill" : "Automatic";
    g.items.push_back(none);
    v.push_back(-1);
    for (int i = 0; i < NPAL; i++) {
        ListItem it;
        it.label = PALETTE[i].name;
        char b[12];
        snprintf(b, sizeof b, "#%06X", (unsigned)PALETTE[i].c);
        it.detail = b;
        g.items.push_back(it);
        v.push_back(i);
    }
    g.chosen = [v, hilite](int i) {
        int k = v[i];
        dlg_pop();
        if (k < 0) cmd_color(0, hilite, true);
        else cmd_color(PALETTE[k].c, hilite, false);
    };
    dlg_push(g);
}
void dlg_spelling_at(Pos a, Pos b, const std::string &word)
{
    Dialog g;
    g.title = "Spelling: English (USA)";
    g.list = true;
    auto sug = spell::suggest(word, 7);
    std::vector<int> act;   // >= 0: a suggestion; -1 ignore once, -2 ignore all, -3 add, -4 close
    ListItem head;
    head.label = "Not in dictionary: " + word;
    head.bold = true;
    head.icon = 0;
    g.items.push_back(head);
    act.push_back(-9);
    for (int i = 0; i < (int)sug.size(); i++) { ListItem it; it.label = "Change to: " + sug[i]; it.indent = 4; g.items.push_back(it); act.push_back(i); }
    if (sug.empty()) { ListItem it; it.label = "(no suggestions)"; it.indent = 4; g.items.push_back(it); act.push_back(-9); }
    for (auto &x : std::vector<std::pair<const char *, int>>{{"Ignore Once", -1}, {"Ignore All", -2}, {"Add to Dictionary", -3}, {"Close", -4}}) {
        ListItem it; it.label = x.first; it.detail = ""; g.items.push_back(it); act.push_back(x.second);
    }
    g.sel = 1;
    g.chosen = [a, b, word, sug, act](int i) {
        int k = act[i];
        if (k == -9) return;
        dlg_pop();
        Doc &d = A.doc;
        if (k >= 0) {
            d.anchor = a; d.cur = b;
            d.type(sug[k]);
            d.end_typing();
            doc_changed();
            cmd_spelling();
        } else if (k == -1) { d.cur = d.anchor = b; mark_view(); cmd_spelling(); }
        else if (k == -2 || k == -3) { spell::add_word(word); save_settings(); d.cur = d.anchor = b; mark_view(); cmd_spelling(); }
        else { d.cur = d.anchor = b; mark_view(); }
    };
    g.hint = "Enter chooses, Esc closes";
    dlg_push(g);
}
