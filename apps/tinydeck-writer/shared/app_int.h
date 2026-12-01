// Inside the app: what app.cpp (the document, files, the CYD) and ui.cpp (this screen: menus,
// toolbars, sidebar, dialogs) share.
#pragma once
#include "app.h"
#include "doc.h"
#include "view.h"
#include "layout.h"
#include "files.h"
#include "spell.h"
#include "gfx.h"
#include "wr.h"
#include <functional>
#include <memory>
#include <string>
#include <vector>

// ---------------------------------------------------------------- the look (LibreOffice's Colibre, light)
namespace col {
const uint32_t BG = 0xF2F2F2, MENU = 0xFAFAFA, TEXT = 0x1E1E1E, DIM = 0x6E6E6E, SEP = 0xC9C9C9, ACCENT = 0x2A6FCE,
               SEL = 0xCFE0F7, SEL_TEXT = 0xFFFFFF, BTN_ON = 0xC5D9F2, BTN_ON_EDGE = 0x7EA6D8, INPUT = 0xFFFFFF, INPUT_EDGE = 0xA9A9A9,
               STATUS = 0xE6E6E6, DECK_TITLE = 0xE4E4E4, ICON = 0x3B3B3B, ICON_BLUE = 0x2A6FCE, WARN = 0xC77C02, ERR = 0xC01C28, OK = 0x2E8540,
               DISABLED = 0xA8A8A8;
}
static inline uint16_t C(uint32_t c) { return gfx::rgb(c); }

// ---------------------------------------------------------------- the screen's parts
const int MENU_H = 12, TB1_Y = 12, TB_H = 16, TB2_Y = 28, DECK_Y = 44, STATUS_Y = 123, STATUS_H = 12;
const int DECK_H = STATUS_Y - DECK_Y, TABS_W = 13;

enum Focus : uint8_t { F_DOC, F_MENU, F_DECK };
enum Deck : uint8_t { D_PROPS, D_STYLES, D_NAV, D_PAGE, D_FIND, D_COUNT };

// ---- a dialog: rows of fields (and buttons), or a list to choose from
struct Field {
    enum Type : uint8_t { LABEL, TEXT, NUM, CHOICE, CHECK, BUTTON, SEP } type = LABEL;
    std::string label;
    std::string *str = nullptr;         // TEXT
    int *val = nullptr;                 // NUM, CHOICE
    bool *flag = nullptr;               // CHECK
    int lo = 0, hi = 100, step = 1;     // NUM
    std::vector<std::string> choices;   // CHOICE
    std::function<std::string(int)> show;   // NUM: how the value reads
    std::function<void()> press;        // BUTTON (and on change of the others)
    bool enabled = true;
};
struct ListItem { std::string label, detail; uint8_t icon = 0; int tag = 0; bool bold = false; int indent = 0; };
struct Dialog {
    std::string title;
    std::vector<Field> f;               // a form...
    std::vector<ListItem> items;        // ...or a list
    bool list = false;
    int sel = 0, top = 0, caret = -1;
    std::function<void(int)> chosen;    // list: Enter on an item
    std::function<bool(const kbd::Event &)> keys;   // extra keys first (true: taken)
    std::function<void()> on_close;
    std::string hint;                   // the line at the bottom
    bool grid = false;                  // special characters
    int cols = 16;
};

struct App {
    Doc doc;
    View view;
    std::string path;                   // where it is saved, empty: never saved
    std::string name = "Untitled 1";
    files::Fmt fmt = files::F_ODT;
    bool keep_fmt_asked = false;
    int untitled_n = 1;
    Clip clip;
    // the CYD
    std::vector<uint8_t> list, sent;
    uint16_t seq = 0;
    bool view_dirty = true, follow = true;
    struct { int x, y, h; bool on; } cur_sent = {-1, -1, -1, false};
    uint32_t cyd_at = 0;
    float want_x = -1;                  // up/down keeps the column
    // this screen
    Focus focus = F_DOC;
    Deck deck = D_PROPS;
    int deck_sel = 0, deck_top = 0;
    int menu = -1, menu_sel = 0, sub = -1, sub_sel = 0;
    std::vector<Dialog> dlg;            // a stack
    bool ui_dirty = true;
    std::string msg;                    // the status bar's message
    uint32_t msg_until = 0;
    int msg_level = 0;
    // find & replace
    std::string find, repl;
    bool mcase = false, words = false;
    std::vector<Mark> marks;
    int find_field = 0, find_caret = 0;
    // settings
    bool autocorrect = true, autospell = true, reopen = true, web_default = true;
    int autosave = 2;                   // minutes, 0 off
    int bright = 80;
    bool inches = false;
    int web_zoom = 75;
    std::vector<std::string> recent;
    uint32_t saved_at = 0, recovery_at = 0, edit_at = 0;
    uint32_t last_version = 0;
    // touch
    int t_state = 0, t_x0 = 0, t_y0 = 0, t_lx = 0, t_ly = 0;
    uint32_t t_down_at = 0, t_last_tap = 0;
    int t_taps = 0;
    bool t_moved = false, t_select = false;
    float t_sy0 = 0, t_sx0 = 0;
};
extern App A;

// ---- app.cpp
void notify(const std::string &m, int level = 0, uint32_t ms = 2500);
void mark_view();                       // the page needs drawing again (and the cursor followed)
void doc_changed();
void cmd_new();
void cmd_open();
void cmd_open_path(const std::string &path);
bool cmd_save();
void cmd_save_as();
void cmd_export_pdf();
void cmd_export_html();
void cmd_close();
void cmd_exit();
void cmd_undo();
void cmd_redo();
void cmd_cut();
void cmd_copy();
void cmd_paste();
void cmd_paste_plain();
void cmd_select_all();
void cmd_bold();
void cmd_italic();
void cmd_underline();
void cmd_double_underline();
void cmd_strike();
void cmd_super();
void cmd_sub();
void cmd_caps_toggle();
void cmd_grow();
void cmd_shrink();
void cmd_align(int a);
void cmd_list(int kind);
void cmd_indent(int dir);
void cmd_style(int s);
void cmd_font(int fam);
void cmd_size(int half_points);
void cmd_color(uint32_t c, bool hilite, bool none);
void cmd_line_spacing(int pct);
void cmd_para_spacing(int dir);
void cmd_clear_direct();
void cmd_page_break();
void cmd_case(int how);
void cmd_marks();
void cmd_view_web(bool web);
void cmd_zoom(int z, int fit);
void cmd_zoom_step(int dir);
void cmd_table_insert(int rows, int cols);
void cmd_find_next(bool fwd);
void cmd_replace_one();
void cmd_replace_all();
void update_marks();
void cmd_goto_page(int page);
void cmd_spelling();
void cmd_insert_text(const std::string &s);
void cmd_field(int which);
void cmd_ruler();
void cmd_bounds();
void save_settings();
std::string fmt_len(int twips);         // "2.00 cm" / "0.79 in"
std::string doc_dir();                  // the documents folder
void add_recent(const std::string &p);
bool want_save_then(std::function<void()> then);   // asks Save / Don't Save / Cancel when there are changes

// ---- ui.cpp
void ui_draw();
bool ui_key(const kbd::Event &e);       // menus, sidebar, dialogs: true if taken
void open_menu(int m);
void deck_show(Deck d, bool focus);
void dlg_push(const Dialog &d);
void dlg_pop();
Dialog *dlg_top();
void dlg_character();
void dlg_paragraph();
void dlg_page();
void dlg_table();
void dlg_special();
void dlg_word_count();
void dlg_properties();
void dlg_zoom();
void dlg_options();
void dlg_about();
void dlg_keys();
void dlg_goto();
void dlg_recent();
void dlg_style_pick();
void dlg_font_pick();
void dlg_size_pick();
void dlg_color_pick(bool hilite);
void dlg_ask(const std::string &title, const std::string &text, std::vector<std::string> buttons, std::function<void(int)> done);
void dlg_input(const std::string &title, const std::string &label, const std::string &init, std::function<void(const std::string &)> done);
void dlg_spelling_at(Pos a, Pos b, const std::string &word);
void dlg_autocorrect();
