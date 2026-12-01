// The Cardputer's side: the keyboard (piano, track keys, knobs, transport) and its screen, which
// shows what you are shaping: the real output as an oscilloscope, the selected track's knobs and
// its 16 steps. The CYD's taps arrive here too, so every change to the song happens on this task.
#include "ui.h"
#include "lcd.h"
#include "board.h"
#include "kbd.h"
#include "hw.h"
#include "song.h"
#include "gen.h"
#include "wire.h"
#include "engine.h"
#include "quest.h"
#include "qui.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <stdio.h>
#include <string.h>
#include <math.h>
#include <string>
#include <vector>
#include <functional>

namespace ui {
namespace {

using song::S;
Surface s_surf(LCD_W, LCD_H, 15);
int s_focus = 1;          // knob 0..7
int s_oct = 0;            // piano octave shift, in scale degrees
char s_toast[48];
uint32_t s_toast_until;
int16_t s_scope[116];

void toast(const char *m)
{
    snprintf(s_toast, sizeof s_toast, "%s", m);
    s_toast_until = hw::millis() + 1500;
    wire::toast(m);
}

inline uint16_t dim(uint16_t c, int pct)   // RGB565 scaled toward black
{
    int r = (c >> 11) * pct / 100, g = ((c >> 5) & 63) * pct / 100, b = (c & 31) * pct / 100;
    return (uint16_t)(r << 11 | g << 5 | b);
}

// ---------------------------------------------------------------- drawing
void draw_knob(Gfx &g, int x, int y, int t, int p, bool focus)
{
    int cx = x + 30, cy = y + 17;
    uint16_t c = GV_TRACK_COLORS[t];
    int v = S.prm[t][p];
    if (!g.rows(y, 42)) return;
    if (focus) g.round(x + 2, y, 56, 41, 6, col::CARD2);
    g.s->fillArc(cx, cy - g.oy, 13, 10, 135, 405, col::LINE);
    int end = 135 + v * 270 / 127;
    if (end > 135) g.s->fillArc(cx, cy - g.oy, 13, 10, 135, end, focus ? c : dim(c, 70));
    float a = end * 3.14159f / 180;
    g.circle(cx + (int)(11.5f * cosf(a)), cy + (int)(11.5f * sinf(a)), 2, col::TEXT);
    char tv[8];
    if (p == 0 && gv_is_melodic(t)) {
        static const char *const W[4] = {"SAW", "SQR", "TRI", "PLS"};
        snprintf(tv, sizeof tv, "%s", W[v / 32]);
    } else if (p == 5 && t == TR_PERC) {
        static const char *const K[4] = {"TOM", "RIM", "BELL", "BLIP"};
        snprintf(tv, sizeof tv, "%s", K[v / 32]);
    } else snprintf(tv, sizeof tv, "%d", v);
    g.text(cx, cy, tv, &F::Font0, col::TEXT, lgfx::middle_center);
    g.text(cx, y + 35, gv_param_name(t, p), &F::Font0, focus ? c : col::FAINT, lgfx::middle_center);
}

void draw_main(Gfx &g)
{
    const gv_global_t &G = S.g;
    int t = G.sel;
    uint16_t c = GV_TRACK_COLORS[t];
    // header
    if (g.rows(0, 16)) {
        g.fill(0, 0, LCD_W, 16, col::CARD);
        char b[32];
        snprintf(b, sizeof b, "%d %s", t + 1, GV_TRACK_NAMES[t]);
        int w = text_w(g.s, b, &F::Font2) + 10;
        g.round(2, 1, w, 14, 4, c);
        g.text(2 + w / 2, 8, b, &F::Font2, col::BG, lgfx::middle_center);
        int x = w + 8;
        if ((G.mute >> t) & 1) { g.text(x, 8, "MUTE", &F::Font0, col::RED, lgfx::middle_left); x += 30; }
        if ((G.solo >> t) & 1) { g.text(x, 8, "SOLO", &F::Font0, col::YEL, lgfx::middle_left); x += 30; }
        if (G.next != G.pattern) snprintf(b, sizeof b, "%c>%c", 'A' + G.pattern, 'A' + G.next);
        else snprintf(b, sizeof b, "%c%s", 'A' + G.pattern, G.chain ? "+" : "");
        g.text(150, 8, b, &F::Font2, G.next != G.pattern ? col::YEL : col::TEXT, lgfx::middle_center);
        // transport
        int px = 176;
        if (G.playing) g.tri(px, 3, px, 13, px + 8, 8, col::GRN);
        else g.fill(px, 4, 8, 8, col::DIM);
        snprintf(b, sizeof b, "%d", G.bpm);
        g.text(px + 12, 8, b, &F::Font2, col::TEXT, lgfx::middle_left);
        if (G.rec) g.circle(LCD_W - 8, 8, 4, (hw::millis() / 400) & 1 ? col::RED : dim(col::RED, 50));
    }
    // oscilloscope of the real output
    const int sx = 2, sy = 18, sw = 116, sh = 84;
    if (g.rows(sy, sh)) {
        g.round(sx, sy, sw, sh, 6, 0x0841);
        g.hline(sx + 4, sy + sh / 2, sw - 8, col::CARD2);
        int mid = sy + sh / 2;
        int prev = mid;
        for (int i = 0; i < sw - 4; i++) {
            int y = mid - s_scope[i] * (sh / 2 - 4) / 32768;
            if (i) {
                g.line(sx + 2 + i - 1, prev + 1, sx + 2 + i, y + 1, dim(c, 35));   // glow
                g.line(sx + 2 + i - 1, prev, sx + 2 + i, y, c);
            }
            prev = y;
        }
        char b[24];
        snprintf(b, sizeof b, "%s %s", GV_KEY_NAMES[G.key], GV_SCALE_NAMES[G.scale]);
        g.text(sx + 5, sy + sh - 10, b, &F::Font0, col::FAINT);
        g.text(sx + sw - 5, sy + 4, GV_STYLE_NAMES[G.style], &F::Font0, col::FAINT, lgfx::top_right);
    }
    // knobs: the page with the focused one
    int page = s_focus / 4;
    for (int k = 0; k < 4; k++) {
        int p = page * 4 + k;
        draw_knob(g, 120 + (k % 2) * 60, 18 + (k / 2) * 42, t, p, p == s_focus);
    }
    if (g.rows(100, 4)) {
        g.fill(176, 101, 4, 2, page == 0 ? c : col::LINE);
        g.fill(182, 101, 4, 2, page == 1 ? c : col::LINE);
    }
    // the selected track's 16 steps, with the playhead
    if (g.rows(105, 13)) {
        int cur = G.playing ? engine::current_step() : -1;
        for (int s = 0; s < GV_STEPS; s++) {
            int x = 2 + s * 15 - (s >= 8 ? 0 : 0);
            gv_step_t st = S.pat[G.pattern][t][s];
            uint16_t bg = (s / 4) % 2 ? col::CARD : col::CARD2;
            if (st.f & ST_ON) bg = (st.f & ST_ACCENT) ? c : dim(c, 70);
            g.round(x, 105, 13, 12, 2, bg);
            if (gv_ratchet(st.f) > 1) g.text(x + 6, 111, "~", &F::Font0, col::BG, lgfx::middle_center);
            if (s == cur) g.frame(x - 1, 104, 15, 14, 3, col::TEXT);
        }
    }
    // footer: a toast, or what the keys do
    if (g.rows(120, 15)) {
        if (s_toast[0] && hw::millis() < s_toast_until) {
            g.round(2, 121, LCD_W - 4, 13, 4, col::CARD2);
            g.text(LCD_W / 2, 127, s_toast, &F::Font0, col::TEXT, lgfx::middle_center);
        } else {
            const char *h = gv_is_melodic(t) ? "a-l q-p play  Fn+arrows knobs  b dice  G0 new beat"
                                             : "a-l hit  1-8 track  Fn+arrows knobs  b dice  G0 new";
            g.text(LCD_W / 2, 127, h, &F::Font0, col::FAINT, lgfx::middle_center);
        }
    }
}

void draw_screen(Gfx &g)
{
    switch (quest::mode()) {
        case QM_HOME: qui::draw_home(g); break;
        case QM_MAP: qui::draw_map(g); break;
        case QM_LESSON: case QM_CHALLENGE: qui::draw_coach(g); break;
        case QM_DONE: qui::draw_done(g); break;
        default: draw_main(g); break;
    }
}

void render(bool force = false)
{
    s_surf.render(draw_screen, 0, LCD_H, force, [] { lcd::lock(); }, [] { lcd::unlock(); });
}

// ---------------------------------------------------------------- menu
struct Item {
    std::string label;
    std::function<std::string()> value;
    std::function<void(int)> change;
    std::function<bool()> action;   // true closes the menu
};

bool run_menu(const char *title, std::vector<Item> &items)
{
    int sel = 0, top = 0;
    const int ROWS = 7, RH = 16;
    s_surf.invalidate();
    kbd::flush_events();
    for (;;) {
        if (sel < top) top = sel;
        if (sel >= top + ROWS) top = sel - ROWS + 1;
        s_surf.render([&](Gfx &g) {
            g.fill(0, 0, LCD_W, 16, col::CARD);
            g.fill(0, 0, 3, 16, GV_TRACK_COLORS[S.g.sel]);
            g.text(8, 8, title, &F::Font2, col::TEXT, lgfx::middle_left);
            for (int i = 0; i < ROWS && top + i < (int)items.size(); i++) {
                Item &it = items[top + i];
                int y = 18 + i * RH;
                bool on = top + i == sel;
                if (on) g.round(2, y, LCD_W - 4, RH - 1, 4, col::CARD2);
                g.text(8, y + RH / 2, it.label.c_str(), &F::Font2, on ? col::TEXT : col::DIM, lgfx::middle_left);
                if (it.value) {
                    char vb[40];
                    snprintf(vb, sizeof vb, on && it.change ? "< %s >" : "%s", it.value().c_str());
                    g.text(LCD_W - 8, y + RH / 2, vb, &F::Font0, on ? GV_TRACK_COLORS[S.g.sel] : col::FAINT, lgfx::middle_right);
                }
            }
        }, 0, LCD_H, false, [] { lcd::lock(); }, [] { lcd::unlock(); });
        kbd::Event e;
        if (!kbd::next_event(&e, 40)) continue;
        Item &it = items[sel];
        switch (e.nav) {
            case kbd::N_UP: sel = (sel + (int)items.size() - 1) % (int)items.size(); break;
            case kbd::N_DOWN: sel = (sel + 1) % (int)items.size(); break;
            case kbd::N_LEFT: case kbd::N_RIGHT: if (it.change) it.change(e.nav == kbd::N_LEFT ? -1 : 1); break;
            case kbd::N_OK:
                if (it.action) { if (it.action()) { s_surf.invalidate(); return true; } }
                else if (it.change) it.change(1);
                break;
            case kbd::N_BACK: s_surf.invalidate(); return false;
            default: break;
        }
    }
}

void load_menu()
{
    static char names[40][24];
    int n = song::list(names, 40);
    if (!n) { toast("no saved songs yet (Ctrl+S)"); return; }
    std::vector<Item> v;
    for (int i = 0; i < n; i++) {
        std::string nm = names[i];
        v.push_back({nm, nullptr, nullptr, [nm] {
                         if (song::load(nm.c_str())) toast(("loaded " + nm).c_str());
                         else toast("could not load");
                         return true;
                     }});
    }
    run_menu("Load song", v);
}

void save_now()
{
    char nm[24];
    if (song::next_name(nm, sizeof nm) && song::save(nm)) toast((std::string("saved ") + nm).c_str());
    else toast("save failed (SD card?)");
}

void main_menu()
{
    static const char *const CHAIN[4] = {"Off", "A-B", "A-D", "A-H"};
    static const uint8_t CHAIN_V[4] = {0, 1, 3, 7};
    std::vector<Item> v;
    v.push_back({"Style", [] { return std::string(GV_STYLE_NAMES[S.g.style]); },
                 [](int d) {
                     int st = S.g.style;
                     for (int k = 0; k < STYLE_COUNT; k++) {   // the next unlocked one
                         st = (st + STYLE_COUNT + d) % STYLE_COUNT;
                         if (quest::style_unlocked(st)) break;
                     }
                     if (st != S.g.style) song::apply_style(st, false);
                     else toast("more styles unlock in Beat Quest");
                 }, nullptr});
    v.push_back({"Key", [] { return std::string(GV_KEY_NAMES[S.g.key]); },
                 [](int d) { S.g.key = (uint8_t)((S.g.key + 12 + d) % 12); song::changed_global(); }, nullptr});
    v.push_back({"Scale", [] { return std::string(GV_SCALE_NAMES[S.g.scale]); },
                 [](int d) { S.g.scale = (uint8_t)((S.g.scale + SC_COUNT + d) % SC_COUNT); song::changed_global(); }, nullptr});
    v.push_back({"Tempo", [] { return std::to_string(S.g.bpm); },
                 [](int d) { int b = S.g.bpm + d * 2; S.g.bpm = (uint8_t)(b < 60 ? 60 : b > 200 ? 200 : b); song::changed_global(); }, nullptr});
    v.push_back({"Swing", [] { return std::to_string(S.g.swing) + "%"; },
                 [](int d) { int s = S.g.swing + d * 4; S.g.swing = (uint8_t)(s < 0 ? 0 : s > 60 ? 60 : s); song::changed_global(); }, nullptr});
    v.push_back({"Volume", [] { return std::to_string(S.g.volume); },
                 [](int d) { int s = S.g.volume + d * 5; S.g.volume = (uint8_t)(s < 0 ? 0 : s > 100 ? 100 : s); song::changed_global(); }, nullptr});
    v.push_back({"Chain", [] {
                     for (int i = 0; i < 4; i++) if (CHAIN_V[i] == S.g.chain) return std::string(CHAIN[i]);
                     return std::string("?");
                 },
                 [](int d) {
                     int i = 0;
                     for (int k = 0; k < 4; k++) if (CHAIN_V[k] == S.g.chain) i = k;
                     S.g.chain = CHAIN_V[(i + 4 + d) % 4];
                     song::changed_global();
                 }, nullptr});
    v.push_back({"New song", [] { return std::string(GV_STYLE_NAMES[S.g.style]); }, nullptr, [] {
                     song::new_song(S.g.style);
                     toast("new song: press Space");
                     return true;
                 }});
    v.push_back({"Save song", nullptr, nullptr, [] { save_now(); return true; }});
    v.push_back({"Load song", nullptr, nullptr, [] { load_menu(); return true; }});
    v.push_back({"Flip big screen", [] { return std::string(S.g.cyd_rot ? "180" : "Normal"); },
                 [](int) { S.g.cyd_rot ^= 1; song::changed_global(); }, nullptr});
    v.push_back({"Home", nullptr, nullptr, [] { quest::go(QM_HOME); return true; }});
    run_menu("Studio", v);
}

// ` in a lesson or a challenge
void quest_menu()
{
    std::vector<Item> v;
    v.push_back({"Resume", nullptr, nullptr, [] { return true; }});
    if (quest::mode() == QM_LESSON) {
        v.push_back({"Hint", nullptr, nullptr, [] { quest::hint(); return true; }});
        v.push_back({"Restart lesson", nullptr, nullptr, [] { quest::start(quest::state().lesson); return true; }});
    }
    v.push_back({"Volume", [] { return std::to_string(S.g.volume); },
                 [](int d) { int s = S.g.volume + d * 5; S.g.volume = (uint8_t)(s < 0 ? 0 : s > 100 ? 100 : s); song::changed_global(); }, nullptr});
    v.push_back({"Lesson map", nullptr, nullptr, [] { quest::go(QM_MAP); return true; }});
    v.push_back({"Home", nullptr, nullptr, [] { quest::go(QM_HOME); return true; }});
    run_menu(quest::mode() == QM_CHALLENGE ? "Copy That Beat" : "Beat Quest", v);
}

// ---------------------------------------------------------------- input
int piano_degree(int key)
{
    using namespace kbd;
    static const uint8_t low[] = {K_A, K_S, K_D, K_F, K_G, K_H, K_J, K_K, K_L, K_SEMI, K_QUOTE};
    static const uint8_t high[] = {K_Q, K_W, K_E, K_R, K_T, K_Y, K_U, K_I, K_O, K_P, K_LBRACKET, K_RBRACKET};
    for (int i = 0; i < (int)sizeof low; i++) if (low[i] == key) return i;
    for (int i = 0; i < (int)sizeof high; i++) if (high[i] == key) return 7 + i;
    return -1;
}

void on_key(const kbd::Event &e)
{
    using namespace kbd;
    gv_global_t &G = S.g;
    int t = G.sel;
    if (e.fn) {   // knobs and clearing
        int step = e.shift ? 8 : 2;
        switch (e.key) {
            case K_SEMI: song::set_param(t, s_focus, S.prm[t][s_focus] + step); return;
            case K_DOT: song::set_param(t, s_focus, S.prm[t][s_focus] - step); return;
            case K_COMMA: if (!e.repeat) s_focus = (s_focus + 7) % 8; return;
            case K_SLASH: if (!e.repeat) s_focus = (s_focus + 1) % 8; return;
            case K_BS: if (!e.repeat) { song::clear(0xFF); toast("pattern cleared"); } return;
            default: return;
        }
    }
    if (e.key == K_MINUS || e.key == K_EQUAL) {
        int b = G.bpm + (e.key == K_EQUAL ? 1 : -1) * (e.shift ? 5 : 1);
        G.bpm = (uint8_t)(b < 60 ? 60 : b > 200 ? 200 : b);
        song::changed_global();
        return;
    }
    if (e.repeat) return;
    if (e.ctrl && e.key == K_S) { save_now(); return; }
    int deg = piano_degree(e.key);
    if (deg >= 0) {
        if (gv_is_melodic(t)) song::live_note(t, deg + s_oct, e.shift);
        else song::live_note(t, 0, e.shift);
        return;
    }
    if (e.key >= K_1 && e.key <= K_8) {
        int n = e.key - K_1;
        if (e.shift) song::mute(n);
        else song::select(n);
        return;
    }
    switch (e.key) {
        case K_SPACE: song::transport(0); break;
        case K_ENTER: song::transport(1); toast(G.rec ? "recording: play the keys" : "recording off"); break;
        case K_TAB: s_focus = (s_focus + 4) % 8; break;
        case K_Z: s_oct -= 7; if (s_oct < -14) s_oct = -14; toast("octave down"); break;
        case K_X: s_oct += 7; if (s_oct > 14) s_oct = 14; toast("octave up"); break;
        case K_C: song::copy(); toast("pattern copied"); break;
        case K_V: toast(song::paste() ? "pasted" : "copy a pattern first (c)"); break;
        case K_B: song::dice(t); toast((std::string("new ") + GV_TRACK_NAMES[t]).c_str()); break;
        case K_N: case K_G0: song::dice(0xFF); toast("new beat!"); break;
        case K_M: song::mute(t); break;
        case K_SLASH: song::solo(t); break;
        case K_COMMA: song::queue_pattern((G.next + 7) % 8); break;
        case K_DOT: song::queue_pattern((G.next + 1) % 8); break;
        case K_BS: song::clear(t); toast((std::string(GV_TRACK_NAMES[t]) + " cleared").c_str()); break;
        case K_GRAVE: main_menu(); break;
        default: break;
    }
}

void on_quest_key(const kbd::Event &e)
{
    using namespace kbd;
    int m = quest::mode();
    if (m == QM_HOME) {
        if (e.nav == N_UP || e.nav == N_LEFT || e.key == K_E) qui::home_move(-1);
        else if (e.nav == N_DOWN || e.nav == N_RIGHT || e.key == K_S) qui::home_move(1);
        else if (e.key >= K_1 && e.key <= K_3) { while (qui::home_sel() != e.key - K_1) qui::home_move(1); }
        else if (e.nav == N_OK || e.key == K_SPACE || e.key == K_G0) {
            static const int modes[3] = {QM_MAP, QM_CHALLENGE, QM_STUDIO};
            quest::go(modes[qui::home_sel()]);
        }
        return;
    }
    if (m == QM_MAP) {
        if (e.nav == N_LEFT || e.nav == N_UP) quest::map_move(-1);
        else if (e.nav == N_RIGHT || e.nav == N_DOWN) quest::map_move(1);
        else if (e.nav == N_OK || e.key == K_SPACE) quest::start(quest::state().lesson);
        else if (e.key == K_GRAVE || e.key == K_G0) quest::go(QM_HOME);
        return;
    }
    if (m == QM_DONE) {
        if (e.repeat) return;
        if (e.nav == N_OK || e.key == K_SPACE) { qui::skip_typing(); quest::next(); }
        else if (e.key == K_GRAVE) quest::go(QM_MAP);
        return;
    }
    // in a lesson or a challenge: the Studio keys work, plus these
    if (e.key == K_GRAVE && !e.repeat) { quest_menu(); return; }
    if (e.key == K_TAB && !e.repeat) { quest::hint(); return; }
    if (m == QM_LESSON && quest::talking() && (e.key == K_ENTER || e.key == K_SPACE) && !e.repeat) {
        qui::skip_typing();
        quest::next();
        return;
    }
    if (m == QM_CHALLENGE) {
        if (e.repeat) return;
        if (e.key == K_ENTER) quest::check();
        else if (e.key == K_L) quest::listen_again();
        else if (e.key == K_SPACE) song::transport(0);
        return;   // no piano or dice in the challenge: it is your ears against Beep's beat
    }
    on_key(e);
}

void on_cmd(const wire::Cmd &c)
{
    gv_global_t &G = S.g;
    const uint8_t *d = c.d;
    switch (c.type) {
        case GV_TOGGLE: if (d[0] < GV_TRACKS && d[1] < GV_STEPS) song::toggle(d[0], d[1], c.len >= 3 ? d[2] : -1); break;
        case GV_SETSTEP:
            if (d[0] < GV_TRACKS && d[1] < GV_STEPS) {
                gv_step_t st = {d[2], d[3]};
                song::set_step(d[0], d[1], st);
            }
            break;
        case GV_SELECT: song::select(d[0]); break;
        case GV_MUTE: song::mute(d[0] & 7); break;
        case GV_SOLO: song::solo(d[0] & 7); break;
        case GV_XY: G.fx_x = d[0] & 127; G.fx_y = d[1] & 127; G.fx_down = d[2]; break;
        case GV_TRANSPORT: song::transport(d[0]); break;
        case GV_SELPAT: song::queue_pattern(d[0]); break;
        case GV_DICE: song::dice(d[0]); toast(d[0] == 0xFF ? "new beat!" : "new part"); break;
        case GV_SETPARAM: if (d[0] < GV_TRACKS && d[1] < GV_PARAMS) song::set_param(d[0], d[1], d[2]); break;
        case GV_FX: engine::set_fx(d[0], d[1]); break;
        case GV_CLEAR: song::clear(d[0]); break;
        case GV_TEMPO: G.bpm = d[0] < 60 ? 60 : d[0] > 200 ? 200 : d[0]; song::changed_global(); break;
        case GV_VIEW: quest::on_event(quest::EV_VIEW, d[0]); break;
        case GV_Q_START: quest::start(d[0]); break;
        case GV_Q_NEXT: qui::skip_typing(); quest::next(); break;
        case GV_Q_GO: quest::go(d[0]); break;
        case GV_Q_HINT: quest::hint(); break;
        case GV_Q_CHECK: quest::check(); break;
        case GV_Q_LISTEN: quest::listen_again(); break;
        default: break;
    }
}

}  // namespace

void run()
{
    s_surf.begin(&lcd::dev());
    render(true);
    uint32_t last_draw = 0, last_save = hw::millis();
    int last_pat = S.g.pattern;
    bool cyd_seen = false;
    for (;;) {
        kbd::Event e;
        while (kbd::next_event(&e, 0)) {
            if (quest::mode() == QM_STUDIO) on_key(e);
            else on_quest_key(e);
        }
        wire::Cmd c;
        while (wire::next_cmd(&c)) on_cmd(c);
        quest::tick();
        // the clock switched patterns at the bar line: show the CYD the new one
        if (S.g.pattern != last_pat) {
            last_pat = S.g.pattern;
            wire::send_pattern(last_pat);
            wire::send_global();
        }
        if (wire::connected() && !cyd_seen) { cyd_seen = true; toast("big screen connected"); }
        uint32_t now = hw::millis();
        if (now - last_draw >= 33) {
            last_draw = now;
            engine::scope(s_scope, 116);
            render();
        }
        if (now - last_save > 20000) {
            last_save = now;
            if (song::dirty()) song::save("autosave");
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

}  // namespace ui
