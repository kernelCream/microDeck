// The Cardputer's screen while the game is on the CYD: companion pages, DS style.
//
//   KEYS   the keyboard as a map, game keys in colour, lit while held, with a legend
//   INFO   box art, cartridge, core, play time, live speed
//   GUIDE  /sd/gbduo/guides/<rom>.txt, Fn+; Fn+. to scroll
//   MAPS   pictures in /sd/gbduo/guides/<rom>/: Fn+arrows pan, Fn+Enter fit, Fn+[ ] picture
//   SAVES  the four save-state slots with thumbnails
// [ and ] change page. A thin status line shows speed, the CYD's frame rate, play time, battery.
#include "pages.h"
#include "lcd.h"
#include "emu.h"
#include "hw.h"
#include "kbd.h"
#include "library.h"
#include "settings.h"
#include "uihelp.h"
#include "board.h"
#include "esp_heap_caps.h"
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <stdlib.h>
#include <vector>
#include <string>
#include <algorithm>

namespace pages {
namespace {

enum Page { P_KEYS, P_INFO, P_GUIDE, P_MAPS, P_SAVES, P_COUNT };
const char *const NAMES[P_COUNT] = {"KEYS", "INFO", "GUIDE", "MAPS", "SAVES"};
constexpr int TAB_H = 13, STAT_Y = 125, BODY_Y = TAB_H, BODY_H = STAT_Y - TAB_H;

Surface *s_surf;
Page s_page = P_KEYS;
bool s_on;
uint64_t s_last_held;
uint32_t s_last_keys, s_last_stat;
char s_toast[48];
uint32_t s_toast_until;
uint16_t s_acc = col::ACCENT;

// ================================================================ guide
struct Guide {
    char base[200] = "";
    FILE *f = nullptr;
    std::vector<uint32_t> lines;
    uint32_t size = 0;
    int top = 0;
    static constexpr int W = 38, LH = 10;   // Font0: 6 px a character, 38 to a line
    int visible() const { return BODY_H / LH; }

    void close()
    {
        if (f) fclose(f);
        f = nullptr;
        std::vector<uint32_t>().swap(lines);
        base[0] = 0;
    }

    void open(const char *b)
    {
        if (!strcmp(base, b)) return;
        close();
        snprintf(base, sizeof base, "%s", b);
        top = 0;
        char p[300];
        snprintf(p, sizeof p, DIR_GUIDES "/%s.txt", b);
        f = fopen(p, "rb");
        if (!f) {
            snprintf(p, sizeof p, DIR_GUIDES "/%s.md", b);
            f = fopen(p, "rb");
        }
        if (f) index();
    }

    // Where every wrapped line starts (fixed-width font: wrapping counts characters).
    void index()
    {
        fseek(f, 0, SEEK_END);
        size = (uint32_t)ftell(f);
        fseek(f, 0, SEEK_SET);
        static char buf[1024];
        uint32_t off = 0, start = 0, space = UINT32_MAX;
        int w = 0, w_space = 0;
        lines.push_back(0);
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0) {
            for (size_t i = 0; i < n; i++, off++) {
                uint8_t c = (uint8_t)buf[i];
                if (c == '\r' || (c & 0xC0) == 0x80) continue;
                if (c == '\n') {
                    start = off + 1;
                    lines.push_back(start);
                    w = 0;
                    space = UINT32_MAX;
                    continue;
                }
                int cw = c == '\t' ? 4 : 1;
                if (w + cw > W && off > start) {
                    if (space != UINT32_MAX && space > start) { start = space + 1; w -= w_space; }
                    else { start = off; w = 0; }
                    lines.push_back(start);
                    space = UINT32_MAX;
                }
                if (c == ' ') { space = off; w_space = w + cw; }
                w += cw;
                if (lines.size() >= 9000) return;
            }
        }
    }

    void scroll(int d)
    {
        top = std::max(0, std::min(top + d, (int)lines.size() - visible()));
    }

    void draw(Gfx &g)
    {
        for (int i = 0; i < visible(); i++) {
            int li = top + i;
            if (li >= (int)lines.size()) break;
            int y = BODY_Y + 1 + i * LH;
            if (!g.rows(y, LH)) continue;
            uint32_t a = lines[li], b = li + 1 < (int)lines.size() ? lines[li + 1] : size;
            if (b - a > 160) b = a + 160;
            char raw[161], t[161];
            fseek(f, a, SEEK_SET);
            size_t n = fread(raw, 1, b - a, f);
            int k = 0;
            for (size_t j = 0; j < n && k < 156; j++) {
                uint8_t c = (uint8_t)raw[j];
                if (c == '\n' || c == '\r' || (c & 0xC0) == 0x80) continue;
                if (c == '\t') { for (int s = 0; s < 4; s++) t[k++] = ' '; continue; }
                t[k++] = (c >= 32 && c < 127) ? (char)c : '?';
            }
            t[k] = 0;
            uint16_t c = col::TEXT;
            const char *shown = t;
            if (t[0] == '#') {
                c = s_acc;
                while (*shown == '#') shown++;
                while (*shown == ' ') shown++;
            } else if (t[0] == '>') c = col::DIM;
            g.text(3, y, shown, &F::Font0, c);
        }
        int total = (int)lines.size(), vis = visible();
        if (total > vis) {
            int bh = std::max(8, BODY_H * vis / total);
            int by = BODY_Y + (BODY_H - bh) * top / std::max(1, total - vis);
            g.fill(LCD_W - 3, by, 2, bh, col::DIM);
        }
    }
} s_guide;

// ================================================================ maps
struct Maps {
    char base[200] = "";
    std::vector<std::string> files;
    int cur = 0, iw = 0, ih = 0, px = 0, py = 0;
    bool fit = false, drawn = false;
    // band-aligned (15-row bands): the header fills bands 0-1, the status line band 8
    static constexpr int VY = 30, VH = 120 - VY;

    void scan(const char *b)
    {
        if (!strcmp(base, b)) return;
        snprintf(base, sizeof base, "%s", b);
        files.clear();
        char dir[300];
        snprintf(dir, sizeof dir, DIR_GUIDES "/%s", b);
        DIR *d = opendir(dir);
        if (d) {
            struct dirent *e;
            while ((e = readdir(d)) != nullptr && files.size() < 64) {
                const char *x = strrchr(e->d_name, '.');
                if (e->d_name[0] == '.' || !x) continue;
                if (!strcasecmp(x, ".png") || !strcasecmp(x, ".jpg") || !strcasecmp(x, ".jpeg") ||
                    !strcasecmp(x, ".bmp") || !strcasecmp(x, ".qoi"))
                    files.push_back(e->d_name);
            }
            closedir(d);
        }
        std::sort(files.begin(), files.end(), [](const std::string &a, const std::string &c) {
            return strcasecmp(a.c_str(), c.c_str()) < 0;
        });
        select(0);
    }
    void path(char *o, size_t n) const { snprintf(o, n, DIR_GUIDES "/%s/%s", base, files[cur].c_str()); }
    void select(int i)
    {
        if (files.empty()) return;
        cur = (i + (int)files.size()) % (int)files.size();
        char p[400];
        path(p, sizeof p);
        iw = ih = 0;
        image_size(p, &iw, &ih);
        px = py = 0;
        drawn = false;
    }
    float scale() const
    {
        if (!fit || iw <= 0 || ih <= 0) return 1.0f;
        return std::min(1.0f, std::min((float)LCD_W / iw, (float)VH / ih));
    }
    void pan(int dx, int dy)
    {
        if (fit) return;
        int ox = px, oy = py;
        px = std::max(0, std::min(px + dx, iw - LCD_W));
        py = std::max(0, std::min(py + dy, ih - VH));
        if (px != ox || py != oy) drawn = false;
    }
    void header(Gfx &g)
    {
        g.fill(0, BODY_Y, LCD_W, VY - BODY_Y, col::CARD);
        if (files.empty()) return;
        char t[80], nm[48];
        ellipsize(g.s, &F::Font0, files[cur].c_str(), 150, nm, sizeof nm);
        snprintf(t, sizeof t, "%d/%d %s", cur + 1, (int)files.size(), nm);
        g.text(3, BODY_Y + 5, t, &F::Font0, col::DIM);
        g.text(LCD_W - 3, BODY_Y + 5, fit ? "FIT" : "1:1", &F::Font0, s_acc, lgfx::top_right);
    }
    // Straight to the panel (decoding a picture once per band would be far too slow).
    void view()
    {
        if (drawn) return;
        drawn = true;
        lcd::lock();
        LGFX_Device &d = lcd::dev();
        d.setClipRect(0, VY, LCD_W, VH);
        d.fillRect(0, VY, LCD_W, VH, col::BG);
        if (!files.empty()) {
            char p[400];
            path(p, sizeof p);
            float sc = scale();
            int x = 0, y = VY;
            if (fit && iw > 0) {
                x = (LCD_W - (int)(iw * sc)) / 2;
                y = VY + (VH - (int)(ih * sc)) / 2;
            }
            if (!draw_image_file(&d, p, x, y, LCD_W, VH, (int)(px * sc), (int)(py * sc), sc)) {
                d.setFont(&F::Font0);
                d.setTextDatum(lgfx::middle_center);
                d.setTextColor(col::DIM);
                d.drawString("Cannot show this picture", LCD_W / 2, VY + VH / 2);
            }
        }
        d.clearClipRect();
        lcd::unlock();
    }
} s_maps;

// ================================================================ art (small, for INFO)
constexpr int ART = 64;
LGFX_Sprite s_art;
char s_art_for[200];
bool s_art_ok;

void art_load(const char *base)
{
    if (!strcmp(s_art_for, base)) return;
    snprintf(s_art_for, sizeof s_art_for, "%s", base);
    s_art_ok = false;
    char p[300];
    if (!find_file(DIR_ART, base, p, sizeof p)) { s_art.deleteSprite(); return; }
    if (!s_art.getBuffer()) {
        if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) < ART * ART * 2 + 40 * 1024) return;
        s_art.setColorDepth(16);
        s_art.setPsram(false);
        if (!s_art.createSprite(ART, ART)) return;
    }
    s_art.fillScreen(col::CARD);
    int w = 0, h = 0;
    float sc = 1;
    if (image_size(p, &w, &h)) sc = std::min((float)ART / w, (float)ART / h);
    s_art_ok = draw_image_file(&s_art, p, (ART - (int)(w * sc)) / 2, (ART - (int)(h * sc)) / 2, ART, ART, 0, 0, sc);
}

// ================================================================ saves
uint16_t *s_thumbs;   // 4 x 40x36, while the page is shown
emu::SlotInfo s_slots[emu::SLOTS];
int s_newest = -1;
constexpr int TW = 40, TH = 36;

void load_slots()
{
    for (int i = 0; i < emu::SLOTS; i++) s_slots[i] = emu::slot_info(i);
    s_newest = emu::newest_slot();
    if (!s_thumbs) s_thumbs = (uint16_t *)malloc(emu::SLOTS * TW * TH * 2);
    if (!s_thumbs) return;
    uint16_t row[emu::THUMB_W];
    for (int i = 0; i < emu::SLOTS; i++) {
        uint16_t *t = s_thumbs + i * TW * TH;
        for (int y = 0; y < TH; y++) {
            if (!s_slots[i].used || !emu::slot_thumb_rows(i, y * 2, 1, row)) {
                for (int x = 0; x < TW; x++) t[y * TW + x] = 0;
                continue;
            }
            for (int x = 0; x < TW; x++) t[y * TW + x] = row[x * 2];
        }
    }
}

void free_thumbs()
{
    free(s_thumbs);
    s_thumbs = nullptr;
}

// ================================================================ drawing
void draw_tabs(Gfx &g)
{
    if (!g.rows(0, TAB_H)) return;
    const int tw = LCD_W / P_COUNT;
    for (int i = 0; i < P_COUNT; i++) {
        bool on = i == s_page;
        if (on) g.round(i * tw + 1, 1, tw - 2, TAB_H - 2, 3, s_acc);
        g.text(i * tw + tw / 2, TAB_H / 2, NAMES[i], &F::Font0, on ? col::BG : col::FAINT, lgfx::middle_center);
    }
}

void draw_status(Gfx &g)
{
    if (!g.rows(STAT_Y, LCD_H - STAT_Y)) return;
    g.fill(0, STAT_Y, LCD_W, LCD_H - STAT_Y, col::CARD);
    char t[48];
    emu::Stats st = emu::stats();
    if (st.fast) snprintf(t, sizeof t, ">> %d%%", st.speed);
    else snprintf(t, sizeof t, "%d%%  %.0f fps", st.speed, st.shown);
    g.text(3, STAT_Y + 5, t, &F::Font0, st.fast ? col::ORA : col::DIM, lgfx::middle_left);
    fmt_time(t, sizeof t, emu::play_seconds());
    g.text(LCD_W / 2 + 20, STAT_Y + 5, t, &F::Font0, col::DIM, lgfx::middle_center);
    int p = hw::battery_pct();
    int bx = LCD_W - 22;
    g.frame(bx, STAT_Y + 1, 18, 8, 2, col::DIM);
    if (p >= 0) g.fill(bx + 2, STAT_Y + 3, 14 * p / 100, 4, p < 15 ? col::RED : p < 35 ? col::YEL : col::GRN);
    if (s_toast[0] && hw::millis() < s_toast_until) {
        g.round(30, STAT_Y - 16, LCD_W - 60, 15, 5, col::CARD2);
        g.frame(30, STAT_Y - 16, LCD_W - 60, 15, 5, s_acc);
        g.text(LCD_W / 2, STAT_Y - 9, s_toast, &F::Font0, col::TEXT, lgfx::middle_center);
    }
}

struct Role { uint8_t key; uint16_t c; };
const Role ROLES[] = {
    {kbd::K_E, col::BLUE}, {kbd::K_S, col::BLUE}, {kbd::K_A, col::BLUE}, {kbd::K_D, col::BLUE},
    {kbd::K_SEMI, col::BLUE}, {kbd::K_DOT, col::BLUE}, {kbd::K_COMMA, col::BLUE}, {kbd::K_SLASH, col::BLUE},
    {kbd::K_K, col::RED}, {kbd::K_J, col::YEL}, {kbd::K_ENTER, col::DIM}, {kbd::K_SPACE, col::DIM},
    {kbd::K_TAB, col::ORA}, {kbd::K_GRAVE, col::ACCENT}, {kbd::K_BS, col::ACCENT},
    {kbd::K_LBRACKET, col::GRN}, {kbd::K_RBRACKET, col::GRN}, {kbd::K_FN, col::GRN},
    {kbd::K_MINUS, col::FAINT}, {kbd::K_EQUAL, col::FAINT},
};
constexpr int KX = 1, KY = BODY_Y + 2, KW = 16, KH = 13, KP = 17, KR = 14;

void draw_keys(Gfx &g)
{
    uint64_t held = kbd::held();
    for (int k = 0; k < kbd::K_COUNT; k++) {
        int x = KX + (k % 14) * KP, y = KY + (k / 14) * KR;
        if (!g.rows(y, KH)) continue;
        uint16_t bg = col::CARD, fg = col::FAINT;
        for (auto &r : ROLES)
            if (r.key == k) { bg = r.c; fg = col::BG; }
        if (kbd::is_held(held, k)) { bg = col::TEXT; fg = col::BG; }
        g.round(x, y, KW, KH, 2, bg);
        const char *l = kbd::label(k);
        char s[3] = {l[0], (char)(strlen(l) == 2 ? l[1] : 0), 0};   // two letters fit
        g.text(x + KW / 2, y + KH / 2, s, &F::Font0, fg, lgfx::middle_center);
    }
    struct L { uint16_t c; const char *t; };
    static const L legend[8] = {
        {col::BLUE, "D-pad ESAD ;,./"}, {col::RED, "A = K"}, {col::YEL, "B = J"}, {col::DIM, "Start Ent  Sel Spc"},
        {col::ORA, "Fast fwd: hold Tab"}, {col::ACCENT, "Menu ` Del G0 tap"}, {col::GRN, "Pages [ ]  Fn+;/."},
        {col::FAINT, "Vol - =  Fn+S/L"},
    };
    int y0 = KY + 4 * KR + 3;
    for (int i = 0; i < 8; i++) {
        int x = i < 4 ? 3 : 123, y = y0 + (i % 4) * 12;
        if (!g.rows(y, 10)) continue;
        g.round(x, y + 1, 6, 6, 1, legend[i].c);
        g.text(x + 9, y, legend[i].t, &F::Font0, col::DIM);
    }
}

void draw_info(Gfx &g)
{
    const RomInfo &ri = emu::info();
    int ax = 3, ay = BODY_Y + 3;
    if (s_art_ok && s_art.getBuffer()) g.image(ax, ay, ART, ART, (const uint16_t *)s_art.getBuffer());
    else {
        g.round(ax, ay, ART, ART, 4, col::CARD2);
        g.round(ax + 8, ay + 10, 48, 34, 3, s_acc);
        g.round(ax + 11, ay + 13, 42, 28, 2, col::CARD);
        g.text(ax + 32, ay + 54, ri.cgb & 0x80 ? "COLOR" : "GB", &F::Font0, col::DIM, lgfx::middle_center);
    }
    int tx = ART + 9, tw = LCD_W - tx - 3;
    char lines[2][64];
    int n = wrap(g.s, &F::Font2, emu::base(), tw, lines, 2);
    int y = BODY_Y + 2;
    for (int i = 0; i < n; i++, y += 15) g.text(tx, y, lines[i], &F::Font2, col::TEXT);
    y += 2;
    char t[64], a[20], b[20];
    auto row = [&](const char *k, const char *v) {
        g.text(tx, y, k, &F::Font0, col::FAINT);
        g.text(tx + 40, y, v, &F::Font0, col::TEXT);
        y += 10;
    };
    row("System", system_name(ri));
    row("Mapper", library::cart_name(ri.type));
    fmt_size(a, sizeof a, ri.size);
    if (emu::ram_size()) fmt_size(b, sizeof b, emu::ram_size());
    else snprintf(b, sizeof b, "-");
    snprintf(t, sizeof t, "%s RAM %s", a, b);
    row("ROM", t);
    emu::Stats st = emu::stats();
    snprintf(t, sizeof t, "%s%s", emu::core_name(), st.double_speed ? " 2x" : "");
    row("Core", t);
    fmt_time(a, sizeof a, emu::play_seconds());
    row("Played", a);
    snprintf(t, sizeof t, "%d%% %.1f fps", st.speed, st.fps);
    row("Speed", t);
    snprintf(t, sizeof t, "%.0f fps on the CYD", st.shown);
    row("Screen", t);
    if (st.errors) { snprintf(t, sizeof t, "%u bad opcodes", (unsigned)st.errors); row("Errors", t); }
}

void draw_saves(Gfx &g)
{
    const int w = 58;
    for (int i = 0; i < emu::SLOTS; i++) {
        int x = 2 + i * (w + 1), y = BODY_Y + 4;
        if (!g.rows(y, 100)) continue;
        g.round(x, y, w, 104, 4, col::CARD);
        if (i == s_newest) g.frame(x, y, w, 104, 4, s_acc);
        char t[24];
        snprintf(t, sizeof t, "Slot %d", i + 1);
        g.text(x + w / 2, y + 4, t, &F::Font0, col::TEXT, lgfx::top_center);
        int tx = x + (w - TW) / 2, ty = y + 16;
        if (s_slots[i].used && s_thumbs) g.image(tx, ty, TW, TH, s_thumbs + i * TW * TH);
        else {
            g.round(tx, ty, TW, TH, 2, col::BG);
            g.text(tx + TW / 2, ty + TH / 2, "empty", &F::Font0, col::FAINT, lgfx::middle_center);
        }
        if (s_slots[i].used) {
            fmt_time(t, sizeof t, s_slots[i].play_s);
            g.text(x + w / 2, ty + TH + 6, t, &F::Font0, col::DIM, lgfx::top_center);
            if (i == s_newest) g.text(x + w / 2, ty + TH + 18, "newest", &F::Font0, s_acc, lgfx::top_center);
        }
    }
    g.text(LCD_W / 2, BODY_Y + 96, "save/load: menu, or Fn+S / Fn+L (slot 1)", &F::Font0, col::FAINT, lgfx::middle_center);
}

void draw_all(Gfx &g)
{
    draw_tabs(g);
    switch (s_page) {
        case P_KEYS: draw_keys(g); break;
        case P_INFO: draw_info(g); break;
        case P_GUIDE:
            if (s_guide.f) s_guide.draw(g);
            else {
                g.text(LCD_W / 2, BODY_Y + 30, "No guide for this game yet.", &F::Font2, col::DIM, lgfx::middle_center);
                g.text(LCD_W / 2, BODY_Y + 54, "Put a text file on the SD card:", &F::Font0, col::FAINT, lgfx::middle_center);
                char t[260], e[64];
                snprintf(t, sizeof t, "/gbduo/guides/%s.txt", emu::base());
                ellipsize(g.s, &F::Font0, t, LCD_W - 6, e, sizeof e);
                g.text(LCD_W / 2, BODY_Y + 68, e, &F::Font0, col::TEXT, lgfx::middle_center);
            }
            break;
        case P_MAPS:
            s_maps.header(g);
            if (s_maps.files.empty()) {
                g.text(LCD_W / 2, BODY_Y + 36, "No maps for this game yet.", &F::Font2, col::DIM, lgfx::middle_center);
                g.text(LCD_W / 2, BODY_Y + 60, "Put pictures (jpg, bmp, png) in", &F::Font0, col::FAINT, lgfx::middle_center);
                char t[260], e[64];
                snprintf(t, sizeof t, "/gbduo/guides/%s/", emu::base());
                ellipsize(g.s, &F::Font0, t, LCD_W - 6, e, sizeof e);
                g.text(LCD_W / 2, BODY_Y + 74, e, &F::Font0, col::TEXT, lgfx::middle_center);
            }
            break;
        case P_SAVES: draw_saves(g); break;
        default: break;
    }
    draw_status(g);
}

void render(int y0, int y1, bool force)
{
    if (!s_on || !s_surf) return;
    auto lk = [] { lcd::lock(); };
    auto ul = [] { lcd::unlock(); };
    if (s_page == P_MAPS && !s_maps.files.empty()) {
        if (y0 < Maps::VY) s_surf->render(draw_all, y0, std::min(y1, Maps::VY), force, lk, ul);
        if (y1 > Maps::VY + Maps::VH) s_surf->render(draw_all, std::max(y0, Maps::VY + Maps::VH), y1, force, lk, ul);
        s_maps.view();
        return;
    }
    s_surf->render(draw_all, y0, y1, force, lk, ul);
}

void goto_page(int p)
{
    if (s_page == P_SAVES) free_thumbs();
    s_page = (Page)((p + P_COUNT) % P_COUNT);
    if (s_page == P_SAVES) load_slots();
    if (s_page == P_INFO) art_load(emu::base());
    s_maps.drawn = false;
    s_surf->invalidate();
    lcd::lock();
    lcd::dev().fillScreen(col::BG);
    lcd::unlock();
    render(0, LCD_H, true);
}

}  // namespace

void enter(Surface *surf)
{
    s_surf = surf;
    s_on = true;
    s_acc = emu::is_cgb() ? col::ACCENT : col::GB;
    s_guide.open(emu::base());
    s_maps.scan(emu::base());
    s_maps.drawn = false;
    if (s_page == P_SAVES) load_slots();
    if (s_page == P_INFO) art_load(emu::base());
    s_surf->invalidate();
    lcd::lock();
    lcd::dev().fillScreen(col::BG);
    lcd::unlock();
    render(0, LCD_H, true);
}

void leave(bool game_over)
{
    s_on = false;
    free_thumbs();
    if (game_over) {
        s_guide.close();
        s_maps.base[0] = 0;
        s_art.deleteSprite();
        s_art_for[0] = 0;
    }
}

void key(const kbd::Event &e)
{
    if (!s_on) return;
    using namespace kbd;
    if (!e.fn && e.key == K_LBRACKET) { goto_page(s_page - 1); return; }
    if (!e.fn && e.key == K_RBRACKET) { goto_page(s_page + 1); return; }
    if (!e.fn) return;
    int dx = e.key == K_COMMA ? -1 : e.key == K_SLASH ? 1 : 0;
    int dy = e.key == K_SEMI ? -1 : e.key == K_DOT ? 1 : 0;
    if (s_page == P_GUIDE && dy) { s_guide.scroll(dy * (s_guide.visible() - 1)); render(BODY_Y, STAT_Y, false); }
    if (s_page == P_MAPS) {
        if (dx || dy) s_maps.pan(dx * 80, dy * 60);
        if (e.key == K_ENTER) { s_maps.fit = !s_maps.fit; s_maps.px = s_maps.py = 0; s_maps.drawn = false; }
        if (e.key == K_LBRACKET) s_maps.select(s_maps.cur - 1);
        if (e.key == K_RBRACKET) s_maps.select(s_maps.cur + 1);
        render(0, LCD_H, false);
    }
}

void tick()
{
    if (!s_on) return;
    uint32_t now = hw::millis();
    uint64_t h = kbd::held();
    if (s_page == P_KEYS && h != s_last_held && now - s_last_keys > 30) {
        s_last_held = h;
        s_last_keys = now;
        render(KY, KY + 4 * KR, false);
    }
    if (now - s_last_stat > 1000 || (s_toast_until && now > s_toast_until)) {
        if (s_toast_until && now > s_toast_until) { s_toast_until = 0; s_toast[0] = 0; }
        s_last_stat = now;
        if (s_page == P_INFO) render(BODY_Y, LCD_H, false);
        else render(STAT_Y - 17, LCD_H, false);
    }
}

void toast(const char *msg)
{
    snprintf(s_toast, sizeof s_toast, "%s", msg);
    s_toast_until = hw::millis() + 1800;
    s_last_stat = 0;
}

void refresh_saves()
{
    if (s_on && s_page == P_SAVES) {
        load_slots();
        render(BODY_Y, STAT_Y, false);
    }
}

void redraw()
{
    if (!s_on) return;
    s_surf->invalidate();
    s_maps.drawn = false;
    render(0, LCD_H, true);
}

}  // namespace pages
