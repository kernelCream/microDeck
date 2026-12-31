// Groove: a pocket groovebox, and Beat Quest, which teaches it. The sound and the song are Core 1's (shared/groove);
// this keeps a mirror of the song, draws it, takes the touches and the keys, and looks after the files.
#include "wm.h"
#include "core1.h"
#include "os.h"
#include "util.h"
#include "vfs.h"
#include "../../shared/groove/groove.h"
#include <math.h>
#include <string.h>
#include <algorithm>
#include <mutex>

using namespace wm;

namespace {
enum { T_BEAT, T_NOTES, T_FX, T_MIX };
const Color TC[GV_TRACKS] = {hex(0xFF6B78), hex(0xFF9A5C), hex(0xF6C453), hex(0x8FD675), hex(0x4FD1B5), hex(0x5AA2FF), hex(0xA98BFF), hex(0xF08AC8)};
const char *const TN[GV_TRACKS] = {"Kick", "Snare", "Clap", "Hat", "Perc", "Bass", "Lead", "Chord"};
const uint32_t MAGIC = 0x31474454;   // "TDG1", as the first Groove wrote them

struct Groove : App {
    // ---- filled by the link's thread
    std::mutex mx;
    gv_song_t in = {};
    gv_quest_t inq = {};
    uint16_t inghost[GV_TRACKS] = {};
    uint8_t innote[GV_STEPS] = {}, instars[GV_LESSONS] = {}, inlvl[GV_TRACKS + 1 + GV_BANDS] = {};
    std::string insay, inprog, intoast;
    int instep = -1;
    uint32_t inflash[GV_TRACKS] = {};
    bool news = false, want_all = false, fresh = false, heard = false, differs = false;

    // ---- what the views draw
    gv_song_t S = {};
    gv_quest_t Q = {};
    uint16_t ghost[GV_TRACKS] = {};
    uint8_t gnote[GV_STEPS] = {}, stars[GV_LESSONS] = {}, lvl[GV_TRACKS + 1 + GV_BANDS] = {};
    std::string say;
    int step = -1;
    uint32_t flash[GV_TRACKS] = {};

    int tab = 0, base[3] = {0, 5, 0}, knob = 1, oct = 0, err = 0;
    ListState hs, ls;
    std::string name, path, pending;      // the song's name and file; a file to open once the engine is up
    uint32_t asked = 0, saved_at = 0;
    uint16_t kept = 0;                    // gv_sum of what's in the autosave
    bool crush = false, stutter = false;
    std::vector<std::string> files;

    // ---- Core 1
    static void tell(uint8_t t) { c1::groove_send(t, nullptr, 0); }
    static void tell(uint8_t t, uint8_t a) { c1::groove_send(t, &a, 1); }
    static void tell(uint8_t t, uint8_t a, uint8_t b) { const uint8_t m[2] = {a, b}; c1::groove_send(t, m, 2); }
    static void tell(uint8_t t, uint8_t a, uint8_t b, uint8_t c) { const uint8_t m[3] = {a, b, c}; c1::groove_send(t, m, 3); }

    void opened(const std::string &arg) override
    {
        pending = arg;
        ui.focus("home");
        std::string d;
        inprog.clear();
        err = c1::groove_listen([this](uint8_t t, const uint8_t *p, size_t n) { got(t, p, n); });
    }
    ~Groove() override
    {
        c1::groove_listen(nullptr);
        keep();
    }
    void got(uint8_t t, const uint8_t *p, size_t n)
    {
        std::lock_guard<std::mutex> lk(mx);
        heard = news = true;
        const uint32_t now = os::millis();
        switch (t) {
            case GV_HELLO: fresh = n > 1 && p[1]; break;
            case GV_GLOBAL: if (n == sizeof in.g) memcpy(&in.g, p, n); break;
            case GV_PATTERN: if (n == 1 + sizeof in.pat[0] && p[0] < GV_PATTERNS) memcpy(in.pat[p[0]], p + 1, n - 1); break;
            case GV_ALLPARAMS: if (n == sizeof in.prm) memcpy(in.prm, p, n); break;
            case GV_STEP: if (n == 5 && p[0] < GV_PATTERNS && p[1] < GV_TRACKS && p[2] < GV_STEPS) in.pat[p[0]][p[1]][p[2]] = {p[3], p[4]}; break;
            case GV_PARAM: if (n == 3 && p[0] < GV_TRACKS && p[1] < GV_PARAMS) in.prm[p[0]][p[1]] = p[2]; break;
            case GV_PLAY:
                if (n < 4) break;
                instep = p[0] & 15;
                in.g.pattern = p[1] & 7;
                for (int k = 0; k < GV_TRACKS; k++) if (p[2] >> k & 1) inflash[k] = now;
                break;
            case GV_METER: if (n == sizeof inlvl) memcpy(inlvl, p, n); break;
            case GV_TOAST: intoast.assign((const char *)p, n); break;
            case GV_QUEST: if (n == sizeof inq) memcpy(&inq, p, n); break;
            case GV_GHOST: if (n == sizeof inghost + sizeof innote) memcpy(inghost, p, sizeof inghost), memcpy(innote, p + sizeof inghost, sizeof innote); break;
            case GV_MAP: if (n == sizeof instars) memcpy(instars, p, n); break;
            case GV_COACH: insay.assign((const char *)p, n); for (auto &c : insay) if (c == '\n') c = ' '; break;
            case GV_PROGRESS: inprog.assign((const char *)p, n); break;
            case GV_SUM: if (n == 2) { uint16_t c; memcpy(&c, p, 2); const bool d = c != gv_sum(&in); want_all = d && differs; differs = d; } break;   // twice running: something went missing
            default: break;
        }
    }

    // ---- files
    static std::string conf() { const std::string d = os::self()->getenv("HOME") + "/.config/groove"; vfs::mkdir(os::self()->getenv("HOME") + "/.config"); vfs::mkdir(d); return d; }
    static std::string folder()
    {
        const std::string m = vfs::isdir("/mnt/sd") ? "/mnt/sd/Music" : os::self()->getenv("HOME") + "/Music";
        vfs::mkdir(m), vfs::mkdir(m + "/Groove");
        return m + "/Groove";
    }
    bool write(const std::string &p)
    {
        gv_song_t c = S;
        c.g.playing = c.g.rec = c.g.fx_down = 0;
        const uint32_t h[2] = {MAGIC, sizeof c};
        std::string d((const char *)h, 8);
        d.append((const char *)&c, sizeof c);
        const std::string t = p + "~";
        if (vfs::write_file(t, d)) { vfs::unlink(t); return false; }
        return vfs::rename(t, p) == 0;
    }
    static bool read(const std::string &p, gv_song_t *o)
    {
        std::string d;
        uint32_t h[2];
        if (vfs::read_file(p, &d) || d.size() != 8 + sizeof *o) return false;
        memcpy(h, d.data(), 8);
        if (h[0] != MAGIC || h[1] != sizeof *o) return false;
        memcpy(o, d.data() + 8, sizeof *o);
        return true;
    }
    void push(const gv_song_t &s)
    {
        uint8_t m[1 + sizeof s.pat[0]];
        for (int p = 0; p < GV_PATTERNS; p++) { m[0] = (uint8_t)p; memcpy(m + 1, s.pat[p], sizeof s.pat[p]); c1::groove_send(GV_PUTPAT, m, sizeof m); }
        uint8_t r[sizeof s.g + sizeof s.prm];
        memcpy(r, &s.g, sizeof s.g), memcpy(r + sizeof s.g, s.prm, sizeof s.prm);
        c1::groove_send(GV_PUTREST, r, sizeof r);
    }
    void keep()   // the song as it is now, for next time; a lesson's beat isn't the user's song
    {
        if (!heard || Q.mode == QM_LESSON || Q.mode == QM_CHALLENGE || Q.mode == QM_DONE) return;
        const uint16_t c = gv_sum(&S);
        if (c != kept && write(conf() + "/autosave.tdg")) kept = c;
    }
    bool load(const std::string &p)
    {
        gv_song_t s;
        if (!read(p, &s)) { toast(vfs::basename(p) + " isn't one of Groove's songs", I_WARNING); return false; }
        push(s);
        path = p, name = vfs::basename(p).substr(0, vfs::basename(p).rfind('.'));
        tell(GV_Q_GO, QM_STUDIO);
        return true;
    }
    void save_as(const std::string &n)
    {
        std::string c;
        for (char k : n) c += k == '/' ? '-' : k;
        const std::string p = folder() + "/" + c + ".tdg";
        if (!write(p)) { toast("It couldn't be saved", I_WARNING); return; }
        path = p, name = c;
        tell(GV_SAVED);
        toast("Saved " + c, I_SAVE);
    }
    void save()
    {
        if (!name.empty()) { save_as(name); return; }
        const std::string d = folder();
        char b[24];
        for (int i = 1; i < 1000; i++) { snprintf(b, sizeof b, "Beat %d", i); if (!vfs::exists(d + "/" + b + ".tdg")) break; }
        ui.prompt("save", "Name of the song", b, "Save");
    }
    void wake()   // Core 1's engine has just started: it knows nothing
    {
        std::string d;
        if (!vfs::read_file(conf() + "/progress", &d) && !d.empty()) c1::groove_send(GV_PUTPROG, d.data(), d.size());
        gv_song_t s;
        if (read(conf() + "/autosave.tdg", &s)) push(s), kept = gv_sum(&s); else tell(GV_NEWSONG, STYLE_LOFI);
        tell(GV_REQ_SYNC);
    }

    int period() override { return S.g.playing || Q.mode == QM_LESSON || Q.mode == QM_CHALLENGE ? 40 : 80; }
    bool tick() override
    {
        std::string prog, t;
        bool now_all, now_fresh, changed;
        {
            std::lock_guard<std::mutex> lk(mx);
            changed = news;
            if (news) {
                S = in, Q = inq, step = in.g.playing ? instep : -1, say = insay;
                memcpy(ghost, inghost, sizeof ghost), memcpy(gnote, innote, sizeof gnote), memcpy(stars, instars, sizeof stars), memcpy(lvl, inlvl, sizeof lvl), memcpy(flash, inflash, sizeof flash);
            }
            news = false;
            prog.swap(inprog), t.swap(intoast);
            now_all = want_all, now_fresh = fresh;
            want_all = fresh = false;
        }
        const uint32_t now = os::millis();
        if (!prog.empty()) vfs::write_file(conf() + "/progress", prog);
        if (!t.empty() && Q.mode != QM_DONE) toast(t, I_GROOVE);
        if (now_fresh && now - asked > 400) asked = now, wake();
        else if ((now_all || !heard) && now - asked > 700) {
            asked = now;
            if (err && c1::status().online) err = c1::groove_listen([this](uint8_t k, const uint8_t *p, size_t n) { got(k, p, n); });
            tell(GV_REQ_SYNC);
        }
        if (heard && !pending.empty() && now - asked > 300) { const std::string p = pending; pending.clear(); load(p); }
        if (now - saved_at > 20000) saved_at = now, keep();
        hold(now);
        if (changed) lower_dirty();
        return changed || drag != D_NONE;
    }

    // ---- where things are
    bool talking() const { return Q.mode == QM_LESSON && Q.phase == QP_TALK; }
    bool lesson() const { return Q.mode == QM_LESSON || Q.mode == QM_CHALLENGE; }
    bool pads() const { return Q.mode == QM_STUDIO || Q.mode == QM_LESSON || (Q.mode == QM_CHALLENGE && Q.phase == QP_BUILD); }
    bool open_track(int t) const { return Q.tracks >> t & 1; }
    Rect area() const { Rect r = {0, 0, ui.w, ui.h}; r.top(30); if (lesson()) r.top(26); return r; }
    static constexpr int LAB = 46;
    int sel() const { return S.g.sel & 7; }
    int mel() const { return gv_is_melodic(sel()) ? sel() : TR_LEAD; }
    int rows(const Rect &r) const { return std::max(4, (r.h - 28) / 18); }
    const gv_step_t &at(int t, int s) const { return S.pat[S.g.pattern & 7][t][s]; }
    void put(int t, int s, gv_step_t v) { S.pat[S.g.pattern & 7][t][s] = v; std::lock_guard<std::mutex> lk(mx); in.pat[in.g.pattern & 7][t][s] = v; }
    static std::string note_name(const gv_global_t &g, int t, int deg)
    {
        if (t == TR_CHORD) { static const char *const R[7] = {"I", "II", "III", "IV", "V", "VI", "VII"}; return std::string(R[deg % 7]) + (deg >= 7 ? "'" : ""); }
        const int m = 12 * ((t == TR_BASS ? 2 : 3) + 1 + g.octave[t - TR_BASS] - 4) + g.key + gv_degree_semis(g.scale, deg);
        return std::string(GV_KEY_NAMES[m % 12]) + std::to_string(m / 12 - 1);
    }

    // ---- fingers on the pads. The pads don't go through the toolkit: painting, holding and faders are their own.
    enum { D_NONE, D_PADS, D_NOTES, D_LABEL, D_XY, D_FADER, D_FX } drag = D_NONE;
    int dt = 0, ds = 0, dn = 0, held_n = 0;
    bool don = false, dlate = false, moved = false;
    uint32_t down_at = 0;
    int px = 64, py = 0;

    void toggle(int t, int s, int note)
    {
        gv_step_t v = at(t, s);
        const bool on = v.f & ST_ON;
        if (on && note >= 0 && v.n != note) v.n = (uint8_t)note;
        else if (on) v.f &= (uint8_t)~ST_ON;
        else v.f = ST_ON, v.n = note >= 0 ? (uint8_t)note : v.n;
        put(t, s, v);
        if (note >= 0) tell(GV_TOGGLE, (uint8_t)t, (uint8_t)s, (uint8_t)note); else tell(GV_TOGGLE, (uint8_t)t, (uint8_t)s);
    }
    void paint(int t, int s, int note, bool on)
    {
        gv_step_t v = at(t, s);
        if (((v.f & ST_ON) != 0) == on && (note < 0 || !on || v.n == note)) return;
        toggle(t, s, note);
    }
    void xy(const Event &e, bool on)
    {
        const Rect r = pad_rect();
        px = std::max(0, std::min(127, (e.x - r.x) * 127 / std::max(1, r.w))), py = std::max(0, std::min(127, 127 - (e.y - r.y) * 127 / std::max(1, r.h)));
        S.g.fx_down = on, S.g.fx_x = (uint8_t)px, S.g.fx_y = (uint8_t)py;
        tell(GV_XY, (uint8_t)px, (uint8_t)py, on);
    }
    Rect pad_rect() const { Rect r = area().in(6, 6); r.right(84); return r; }
    Rect fx_button(int i) const { Rect r = area().in(6, 6); r = r.right(78); const int h = (r.h - 12) / 4; return {r.x, r.y + i * (h + 4), r.w, h}; }

    bool touch(Event &e)
    {
        Rect r = area();
        if (e.t == Event::DOWN) {
            if (!r.has(e.x, e.y)) return false;
            down_at = os::millis(), moved = false, held_n = 0, dlate = false;
            if (tab == T_BEAT) {
                const int t = std::min(7, (e.y - r.y) * GV_TRACKS / r.h);
                if (e.x < LAB) { drag = D_LABEL, dt = t; return true; }
                const int s = std::min(15, (e.x - LAB) * GV_STEPS / (ui.w - LAB - 2));
                if (!open_track(t)) { toast("Not in this step", I_LOCK); return true; }
                drag = D_PADS, dt = t, ds = s, dn = -1;
                don = !(at(t, s).f & ST_ON);
                if (don) toggle(t, s, -1); else dlate = true;   // lit already: a hold makes it louder, a tap takes it away
                return true;
            }
            if (tab == T_NOTES) {
                const int n = rows(r);
                r.bottom(28);
                if (!r.has(e.x, e.y)) return false;
                const int t = mel(), row = std::min(n - 1, (e.y - r.y) * n / r.h), deg = base[t - TR_BASS] + n - 1 - row;
                if (e.x < LAB) { tell(GV_NOTE, (uint8_t)t, (uint8_t)deg, 0); drag = D_FX, dt = -1; return true; }
                if (!open_track(t)) { toast("Not in this step", I_LOCK); return true; }
                const int s = std::min(15, (e.x - LAB) * GV_STEPS / (ui.w - LAB - 2));
                drag = D_NOTES, dt = t, ds = s, dn = deg;
                don = !((at(t, s).f & ST_ON) && at(t, s).n == deg);
                if (don) { toggle(t, s, deg); if (!S.g.playing) tell(GV_NOTE, (uint8_t)t, (uint8_t)deg, 0); } else dlate = true;
                return true;
            }
            if (tab == T_FX) {
                if (pad_rect().has(e.x, e.y)) { drag = D_XY; xy(e, true); return true; }
                for (int i = 0; i < 4; i++)
                    if (fx_button(i).has(e.x, e.y)) {
                        drag = D_FX, dt = i;
                        if (i < 2) stutter = true, tell(GV_FX, FX_STUTTER, (uint8_t)(i + 1));
                        else if (i == 2) crush = !crush, tell(GV_FX, FX_CRUSH, crush);
                        else tell(GV_DICE, 0xFF);
                        return true;
                    }
                return true;
            }
            const int t = std::min(7, e.x * GV_TRACKS / ui.w);
            if (e.y > r.b() - 30) { if (e.x * GV_TRACKS % ui.w < ui.w / 2) tell(GV_MUTE, (uint8_t)t); else tell(GV_SOLO, (uint8_t)t); return true; }
            drag = D_FADER, dt = t;
            tell(GV_SELECT, (uint8_t)t);
            fader(e);
            return true;
        }
        if (drag == D_NONE) return false;
        if (e.t == Event::MOVE) {
            if (drag == D_PADS || drag == D_NOTES) {
                const int s = std::max(0, std::min(15, (e.x - LAB) * GV_STEPS / (ui.w - LAB - 2)));
                if (s != ds) {
                    if (dlate) paint(dt, ds, dn, false), dlate = false;
                    moved = true;
                    for (int k = ds; k != s;) { k += s > k ? 1 : -1; paint(dt, k, dn, don); }
                    ds = s;
                }
            } else if (drag == D_XY) xy(e, true);
            else if (drag == D_FADER) fader(e);
            return true;
        }
        if (e.t == Event::UP) {
            if ((drag == D_PADS || drag == D_NOTES) && dlate && !held_n) toggle(dt, ds, dn);
            else if (drag == D_LABEL && !held_n) tell(GV_SELECT, (uint8_t)dt), S.g.sel = (uint8_t)dt;
            else if (drag == D_XY) xy(e, false);
            else if (drag == D_FX && dt >= 0 && dt < 2) stutter = false, tell(GV_FX, FX_STUTTER, 0);
            drag = D_NONE;
            return true;
        }
        return false;
    }
    void fader(const Event &e)
    {
        const Rect r = mix_rect(dt);
        const int v = std::max(0, std::min(127, (r.b() - e.y) * 127 / std::max(1, r.h)));
        if (S.prm[dt][P_7_LEVEL] == v) return;
        S.prm[dt][P_7_LEVEL] = (uint8_t)v;
        { std::lock_guard<std::mutex> lk(mx); in.prm[dt][P_7_LEVEL] = (uint8_t)v; }
        tell(GV_SETPARAM, (uint8_t)dt, P_7_LEVEL, (uint8_t)v);
    }
    void hold(uint32_t now)
    {
        if (moved || (drag != D_PADS && drag != D_NOTES && drag != D_LABEL) || (int)(now - down_at) < 480 * (held_n + 1)) return;
        held_n++;
        if (drag == D_LABEL) { if (held_n == 1) tell(GV_MUTE, (uint8_t)dt); }
        else tell(GV_CYCLE, (uint8_t)dt, (uint8_t)ds);
    }

    // ---- keys
    void leave() { if (Q.mode == QM_LESSON) tell(GV_Q_GO, QM_MAP); else if (Q.mode != QM_HOME) keep(), tell(GV_Q_GO, QM_HOME); }
    bool studio_key(const Key &k)
    {
        const int t = sel();
        const uint16_t c = k.code;
        if (k.mods & (M_OPT | M_ALT)) return false;
        if (k.mods & M_CTRL) {
            if (k.repeat) return true;
            switch (c) {
                case 's': save(); return true;
                case 'c': tell(GV_COPY); toast("Copied pattern " + std::string(1, (char)('A' + S.g.pattern)), I_COPY); return true;
                case 'v': tell(GV_PASTE); return true;
                case 'o': open_list(); return true;
                case 'n': ui.open_menu("new", "New song in the style of", styles()); return true;
                default: return false;
            }
        }
        const bool shift = k.mods & M_SHIFT;
        switch (c) {
            case K_UP: case K_DOWN: {
                if (tab == T_FX) { py = std::max(0, std::min(127, py + (c == K_UP ? 8 : -8))); S.g.fx_down = 1; tell(GV_XY, (uint8_t)px, (uint8_t)py, 1); return true; }
                const int v = std::max(0, std::min(127, S.prm[t][knob] + (c == K_UP ? 1 : -1) * (shift ? 10 : 4)));
                S.prm[t][knob] = (uint8_t)v;
                { std::lock_guard<std::mutex> lk(mx); in.prm[t][knob] = (uint8_t)v; }
                tell(GV_SETPARAM, (uint8_t)t, (uint8_t)knob, (uint8_t)v);
                return true;
            }
            case K_LEFT: case K_RIGHT:
                if (tab == T_FX) { px = std::max(0, std::min(127, px + (c == K_RIGHT ? 8 : -8))); S.g.fx_down = 1; tell(GV_XY, (uint8_t)px, (uint8_t)py, 1); return true; }
                knob = (knob + (c == K_RIGHT ? 1 : 7)) & 7;
                return true;
            case '-': case '=': { const int b = std::max(60, std::min(200, S.g.bpm + (c == '=' ? 1 : -1) * (shift ? 5 : 1))); S.g.bpm = (uint8_t)b; tell(GV_TEMPO, (uint8_t)b); return true; }
            default: break;
        }
        // the piano: two rows of white-key steps, all in the song's key
        static const char LO[] = "asdfghjkl;'", HI[] = "qwertyuiop[]";
        const char *p;
        if (c < 128 && c && ((p = strchr(LO, (int)c)) || (p = strchr(HI, (int)c)))) {
            if (k.repeat) return true;
            const int len = GV_SCALE_LEN[S.g.scale % SC_COUNT], d = (int)(strchr(LO, (int)c) ? p - LO : p - HI + len) + oct * len;
            tell(GV_NOTE, (uint8_t)t, (uint8_t)std::max(0, std::min(35, d)), shift);
            return true;
        }
        if (k.repeat) return true;
        switch (c) {
            case ' ': tell(GV_TRANSPORT, 0); return true;
            case K_ENTER: tell(GV_TRANSPORT, 1); return true;
            case K_TAB: if (lesson()) tell(GV_Q_HINT); else knob ^= 4; return true;
            case 'z': case 'x': oct = std::max(0, std::min(2, oct + (c == 'x' ? 1 : -1))); toast(oct ? "Up " + std::to_string(oct) + (oct > 1 ? " octaves" : " octave") : "The usual octave", I_KEYS); return true;
            case 'b': tell(GV_DICE, (uint8_t)t); toast(std::string("A new ") + TN[t], I_DICE); return true;
            case 'n': tell(GV_DICE, 0xFF); toast("A new beat", I_DICE); return true;
            case 'm': tell(GV_MUTE, (uint8_t)t); return true;
            case '/': tell(GV_SOLO, (uint8_t)t); return true;
            case ',': tell(GV_SELPAT, (uint8_t)((S.g.next + 7) & 7)); return true;
            case '.': tell(GV_SELPAT, (uint8_t)((S.g.next + 1) & 7)); return true;
            case K_BKSP: if (tab == T_FX) { S.g.fx_down = 0; tell(GV_XY, 64, 0, 0); } else tell(GV_CLEAR, (uint8_t)t), toast(std::string(TN[t]) + " is empty now", I_TRASH); return true;
            case K_DEL: tell(GV_CLEAR, 0xFF); toast("The pattern is empty now", I_TRASH); return true;
            default: break;
        }
        if (c >= '1' && c <= '8') { if (shift) tell(GV_MUTE, (uint8_t)(c - '1')); else S.g.sel = (uint8_t)(c - '1'), tell(GV_SELECT, S.g.sel); return true; }
        return false;
    }
    bool event(Event &e) override
    {
        if (e.t == Event::USER) { pending = e.s; return true; }
        if (ui.modal()) { drag = D_NONE; return false; }
        if (e.t == Event::DOWN || e.t == Event::MOVE || e.t == Event::UP) return (pads() && !talking()) || drag != D_NONE ? touch(e) : false;
        if (e.t != Event::KEY) return false;
        const Key &k = e.key;
        // Del goes back, but on the pads it empties the sound
        if (k.code == K_ESC || (k.code == K_BKSP && !k.mods && (!pads() || talking()))) { if (Q.mode != QM_HOME) leave(); else if (k.code == K_BKSP && !k.repeat) go_home(); else return false; return true; }
        if (k.mods & (M_OPT | M_ALT)) return false;
        const bool go = k.code == K_ENTER || k.code == ' ';
        if (Q.mode == QM_DONE || talking()) { if (go && !k.repeat) tell(GV_Q_NEXT); return go; }
        if (Q.mode == QM_CHALLENGE && Q.phase == QP_BUILD) { if (k.code == K_ENTER) { tell(GV_Q_CHECK); return true; } if (k.code == 'l') { tell(GV_Q_LISTEN); return true; } }
        return pads() && studio_key(k);
    }

    // ---- drawing
    Color track_color(int t) const { return th.dark ? TC[t] : mix(TC[t], hex(0x000000), 6); }
    void beat(Rect r)
    {
        Gfx &g = ui.g;
        const uint32_t now = os::millis();
        for (int t = 0; t < GV_TRACKS; t++) {
            const int y0 = r.y + r.h * t / GV_TRACKS, y1 = r.y + r.h * (t + 1) / GV_TRACKS;
            const bool off = S.g.solo ? !(S.g.solo >> t & 1) : S.g.mute >> t & 1, no = !open_track(t);
            const Color c = track_color(t);
            if (t == sel()) g.round({2, y0 + 1, LAB - 4, y1 - y0 - 2}, 4, th.card);
            g.fill({5, y0 + 5, 3, y1 - y0 - 10}, off || no ? th.press : c);
            g.text_in({12, y0, LAB - 12, y1 - y0}, TN[t], F10, no ? th.faint : off ? th.faint : t == sel() ? th.text : th.dim);
            for (int s = 0; s < GV_STEPS; s++) {
                const int x0 = LAB + (ui.w - LAB - 2) * s / 16, x1 = LAB + (ui.w - LAB - 2) * (s + 1) / 16;
                const Rect q = {x0 + 1, y0 + 1, x1 - x0 - 2, y1 - y0 - 2};
                const gv_step_t v = at(t, s);
                const bool on = v.f & ST_ON, here = s == step, gh = ghost[t] >> s & 1;
                Color k = on ? c : (s / 4) & 1 ? th.panel : th.card;
                if (on && (off || no)) k = mix(th.card, c, 9);
                else if (on && !(v.f & ST_ACCENT)) k = mix(th.bg, c, 25);
                if (no && !on) k = th.panel;
                if (here) k = on && !off ? mix(k, th.text, now - flash[t] < 90 ? 20 : 8) : on ? mix(k, th.text, 6) : k == th.panel ? th.card : th.press;
                g.round(q, 3, k);
                if (gh && !on) g.round_box(q, 3, now / 300 & 1 ? c : mix(th.bg, c, 14), mix(th.bg, c, 7));
                const int n = gv_ratchet(v.f);
                if (on && n > 1) for (int i = 0; i < n; i++) g.fill({q.x + 2 + i * (q.w - 3) / n, q.b() - 4, std::max(1, (q.w - 3) / n - 1), 2}, th.bg);
                if (on && (v.f & ST_ACCENT)) g.fill({q.x + 3, q.y + 2, q.w - 6, 2}, th.text);
            }
        }
    }
    void notes(Rect r)
    {
        Gfx &g = ui.g;
        const int n = rows(r), t = mel(), len = GV_SCALE_LEN[S.g.scale % SC_COUNT];
        Rect b = r.bottom(28);
        int &bs = base[t - TR_BASS];
        for (int i = 0; i < 3; i++) if (ui.button(b.left(58).in(2, 3), TN[TR_BASS + i], I_NONE, sel() == TR_BASS + i)) S.g.sel = (uint8_t)(TR_BASS + i), tell(GV_SELECT, S.g.sel);
        if (ui.icon_button(b.right(36), I_UP, "nup")) bs = std::min(21, bs + 3);
        if (ui.icon_button(b.right(36), I_DOWN, "ndown")) bs = std::max(0, bs - 3);
        if (!ui.drawing) return;
        const Color c = track_color(t);
        for (int i = 0; i < n; i++) {
            const int deg = bs + n - 1 - i, y0 = r.y + r.h * i / n, y1 = r.y + r.h * (i + 1) / n;
            const bool root = deg % len == 0;
            g.text_in({6, y0, LAB - 10, y1 - y0}, note_name(S.g, t, deg), F10, root ? th.text : th.faint, RIGHT);
            for (int s = 0; s < GV_STEPS; s++) {
                const int x0 = LAB + (ui.w - LAB - 2) * s / 16, x1 = LAB + (ui.w - LAB - 2) * (s + 1) / 16;
                const Rect q = {x0 + 1, y0 + 1, x1 - x0 - 2, y1 - y0 - 1};
                const gv_step_t v = at(t, s);
                const bool on = (v.f & ST_ON) && v.n == deg;
                Color k = on ? (v.f & ST_ACCENT ? c : mix(th.bg, c, 25)) : root ? th.card : (s / 4) & 1 ? th.panel : mix(th.panel, th.card, 16);
                if (s == step) k = on ? mix(k, th.text, 12) : k == th.card ? th.press : th.card;
                g.round(q, 3, k);
                if ((ghost[t] >> s & 1) && gnote[s] == deg && !on) g.round_box(q, 3, c, mix(th.bg, c, 8));
            }
        }
    }
    void fx(Rect)
    {
        if (!ui.drawing) return;
        Gfx &g = ui.g;
        const Rect p = pad_rect();
        g.round(p, RAD, th.panel);
        for (int i = 1; i < 8; i++) g.vline(p.x + p.w * i / 8, p.y + 6, p.h - 12, i == 4 ? th.press : th.card), g.hline(p.x + 6, p.y + p.h * i / 8, p.w - 12, th.card);
        for (int i = 0; i < GV_BANDS; i++) { const int h = lvl[GV_TRACKS + 1 + i] * (p.h - 30) / 255; g.tint({p.x + 6 + (p.w - 12) * i / GV_BANDS, p.b() - 6 - h, (p.w - 12) / GV_BANDS - 1, h}, th.accent, 5); }
        g.text(p.x + 8, p.y + 6, "Muffled", F10, th.faint), g.text(p.r() - 8 - text_w("Thin", F10), p.y + 6, "Thin", F10, th.faint);
        g.text_in({p.x, p.y + 4, p.w, 14}, "More space", F10, th.faint, CENTER);
        const float x = (float)p.x + (float)px * (float)p.w / 127, y = (float)p.b() - (float)py * (float)p.h / 127;
        g.clip = p.meet(ui.body());
        if (S.g.fx_down) { g.vline((int)x, p.y, p.h, mix(th.panel, th.accent, 14)), g.hline(p.x, (int)y, p.w, mix(th.panel, th.accent, 14)); g.circle(x, y, 13, mix(th.panel, th.accent, 14)); }
        g.circle(x, y, 8, S.g.fx_down ? th.accent : th.press);
        g.clip = ui.body();
        static const char *const N[] = {"Stutter", "Slower", "Crush", "New beat"};
        for (int i = 0; i < 4; i++) {
            const Rect q = fx_button(i);
            const bool on = i < 2 ? stutter && drag == D_FX && dt == i : i == 2 && crush;
            g.round(q, RAD, on ? th.accent : th.card);
            g.text_in(q, N[i], F12, on ? th.on_accent : th.text, CENTER);
        }
    }
    Rect mix_rect(int t) const { Rect r = area(); const int x0 = ui.w * t / 8, x1 = ui.w * (t + 1) / 8; return {x0 + 4, r.y + 22, x1 - x0 - 8, r.h - 22 - 34}; }
    void mixer(Rect r)
    {
        if (!ui.drawing) return;
        Gfx &g = ui.g;
        for (int t = 0; t < GV_TRACKS; t++) {
            const Rect q = mix_rect(t);
            const bool off = S.g.solo ? !(S.g.solo >> t & 1) : S.g.mute >> t & 1;
            const Color c = track_color(t);
            g.text_in({q.x - 4, r.y + 3, q.w + 8, 16}, TN[t], F10, t == sel() ? th.text : th.dim, CENTER);
            const int v = S.prm[t][P_7_LEVEL], h = v * q.h / 127, m = std::min(h, lvl[t] * q.h / 255);
            g.round(q, RAD, th.card);
            const Rect was = g.clip;
            g.clip = Rect{q.x, q.b() - h, q.w, h}.meet(was);
            g.round(q, RAD, off ? th.press : mix(th.card, c, 12));
            g.clip = Rect{q.x, q.b() - m, q.w, m}.meet(was);
            if (!off) g.round(q, RAD, c);
            g.clip = was;
            if (h > 3) g.fill({q.x + 4, q.b() - h + 2, q.w - 8, 2}, th.text);
            const Rect a = {q.x - 1, r.b() - 28, q.w / 2, 24}, b = {q.x + q.w / 2 + 1, r.b() - 28, q.w / 2, 24};
            const bool mu = S.g.mute >> t & 1, so = S.g.solo >> t & 1;
            g.round(a, 4, mu ? th.warn : th.card), g.text_in(a, "M", F10, mu ? th.on_accent : th.dim, CENTER);
            g.round(b, 4, so ? th.accent : th.card), g.text_in(b, "S", F10, so ? th.on_accent : th.dim, CENTER);
        }
    }

    std::vector<std::string> styles() const
    {
        std::vector<std::string> v;
        for (auto s : GV_STYLE_NAMES) v.push_back(s);
        return v;
    }
    void open_list()
    {
        files.clear();
        for (auto &d : {folder(), os::self()->getenv("HOME") + "/Music/Groove", std::string("/mnt/sd/tinydeck/songs")}) {
            std::vector<std::string> e;
            if (vfs::list(d, e)) continue;
            for (auto &x : e) if (x.size() > 4 && x.compare(x.size() - 4, 4, ".tdg") == 0 && std::find(files.begin(), files.end(), d + "/" + x) == files.end()) files.push_back(d + "/" + x);
        }
        std::vector<std::string> n;
        for (auto &f : files) n.push_back(vfs::basename(f).substr(0, vfs::basename(f).size() - 4));
        if (n.empty()) toast("No songs are saved yet", I_MUSIC); else ui.open_menu("open", "Open", n);
    }
    void menus()
    {
        int i;
        std::string s;
        if (ui.picked("m", &i)) switch (i) {
            case 0: save(); break;
            case 1: ui.prompt("save", "Name of the song", name, "Save"); break;
            case 2: open_list(); break;
            case 3: ui.open_menu("new", "New song in the style of", styles()); break;
            case 4: ui.open_menu("style", "Sounds and tempo of", styles()); break;
            case 5: ui.open_menu("key", "Key", {GV_KEY_NAMES, GV_KEY_NAMES + 12}); break;
            case 6: ui.open_menu("scale", "Scale", {GV_SCALE_NAMES, GV_SCALE_NAMES + SC_COUNT}); break;
            case 7: ui.open_menu("chain", "Play patterns in turn", {"Only this one", "A to B", "A to C", "A to D", "A to E", "A to F", "A to G", "A to H"}); break;
            case 8: ui.open_menu("swing", "Swing", {"None", "A little", "Some", "A lot"}); break;
            default: leave(); break;
        }
        if (ui.entered("save", &s) && !s.empty()) save_as(s);
        if (ui.picked("open", &i) && i < (int)files.size()) load(files[(size_t)i]);
        if (ui.picked("new", &i)) name.clear(), path.clear(), tell(GV_NEWSONG, (uint8_t)i);
        if (ui.picked("style", &i)) tell(GV_STYLE, (uint8_t)i, 0);
        if (ui.picked("key", &i)) tell(GV_SETG, GS_KEY, (uint8_t)i);
        if (ui.picked("scale", &i)) tell(GV_SETG, GS_SCALE, (uint8_t)i);
        if (ui.picked("chain", &i)) tell(GV_SETG, GS_CHAIN, (uint8_t)i);
        if (ui.picked("swing", &i)) { static const uint8_t W[] = {0, 15, 35, 60}; tell(GV_SETG, GS_SWING, W[i & 3]); }
        if (ui.picked("pat", &i)) tell(GV_SELPAT, (uint8_t)i);
        if (ui.entered("bpm", &s) && atoi(s.c_str())) tell(GV_TEMPO, (uint8_t)std::max(60, std::min(200, atoi(s.c_str()))));
    }

    void studio()
    {
        if (!ui.modal()) ui.typing = true, ui.keys = false;   // letters are the piano; Fn makes the arrows
        Rect r = ui.body(), b = r.top(30);
        if (ui.drawing) ui.g.fill(b, th.panel);
        if (ui.icon_button(b.left(34), S.g.playing ? I_STOP : I_PLAY, "play", S.g.playing)) tell(GV_TRANSPORT, 0);
        if (ui.icon_button(b.left(28), I_RECORD, "rec", S.g.rec)) tell(GV_TRANSPORT, 1);
        if (ui.button(b.left(38).in(1, 4), std::to_string(S.g.bpm).c_str())) ui.prompt("bpm", "Beats a minute, 60 to 200", std::to_string(S.g.bpm), "Set");
        const char pn[3] = {(char)('A' + (S.g.pattern & 7)), S.g.next != S.g.pattern ? (char)('a' + (S.g.next & 7)) : (char)0, 0};
        if (ui.button(b.left(30).in(1, 4), pn)) ui.open_menu("pat", "Pattern", {"A", "B", "C", "D", "E", "F", "G", "H"});
        if (ui.icon_button(b.right(32), I_MORE, "more")) ui.open_menu("m", name.empty() ? "Song" : name, {"Save", "Save as", "Open a song", "New song", "Style", "Key", "Scale", "Chain", "Swing", lesson() ? "Leave the lesson" : "Leave the studio"}, {I_SAVE, I_SAVE, I_FILES, I_PLUS, I_STAR, I_KEYS, I_MUSIC, I_LINK, I_REFRESH, I_LEFT});
        const int was = tab;
        ui.tabs(b, {"Beat", "Notes", "FX", "Mix"}, &tab);
        if (tab != was && !(Q.views >> tab & 1)) tab = was, toast("That page comes later", I_LOCK);
        if (tab != was) {
            tell(GV_VIEW, (uint8_t)tab);
            if (tab == T_NOTES && !gv_is_melodic(sel())) S.g.sel = lesson() && open_track(TR_BASS) ? TR_BASS : TR_LEAD, tell(GV_SELECT, S.g.sel);
        }
        if (lesson()) {
            Rect q = r.top(26);
            if (ui.drawing) {
                ui.g.fill(q, th.sel);
                ui.g.fill({0, q.b() - 2, ui.w * Q.progress / 100, 2}, th.accent);
                char g[sizeof Q.goal + 1] = {};
                memcpy(g, Q.goal, sizeof Q.goal);
                ui.g.text_in({10, q.y, ui.w - 90, q.h}, talking() ? GV_LESSON_TITLES[Q.lesson % GV_LESSONS] : g, F12B, th.text);
            }
            if (!talking()) {
                if (ui.button(q.right(52).in(2, 3), "Hint")) tell(GV_Q_HINT);
                if (Q.mode == QM_CHALLENGE) { if (ui.button(q.right(54).in(2, 3), "Check", I_NONE, true)) tell(GV_Q_CHECK); if (ui.icon_button(q.right(32), I_REFRESH, "again")) tell(GV_Q_LISTEN); }
            }
        }
        if (tab == T_BEAT) { if (ui.drawing) beat(r); }
        else if (tab == T_NOTES) notes(r);
        else if (tab == T_FX) fx(r);
        else mixer(r);
        if (talking()) {
            const Rect c = {14, r.y + 26, ui.w - 28, 116};
            if (ui.drawing) {
                ui.g.tint(r, hex(0), 18);
                ui.g.shadow(c, RAD, 8), ui.g.round(c, RAD, th.card);
                ui.g.clip = c.meet(ui.body());
                beep(ui.g, c.x + 14, c.y + 20, 0);
                ui.g.clip = ui.body();
                ui.g.wrap({c.x + 92, c.y + 14, c.w - 104, 62}, say, F12, th.text);
                ui.g.text(c.x + 14, c.b() - 22, std::to_string(Q.step + 1) + " of " + std::to_string(Q.nsteps), F10, th.faint);
            }
            if (ui.button({c.r() - 92, c.b() - 38, 82, 30}, "Next", I_NONE, true)) tell(GV_Q_NEXT);
        }
    }

    // Beep, who teaches: a little radio whose eyes are its speakers
    void beep(Gfx &g, int x, int y, int mood)
    {
        const Color body = hex(0x8270FF), face = hex(0x181A2A), light = hex(0xE8ECF4);
        const int pulse = std::max(lvl[TR_KICK], lvl[GV_TRACKS]) * 3 / 255;
        const bool blink = os::millis() % 3200 < 120;
        g.round({x + 14, y - 6, 34, 12}, 5, mix(body, 0, 10)), g.round({x + 18, y - 3, 26, 8}, 3, th.card);
        g.round({x, y, 62, 46}, 9, body), g.round({x + 4, y + 4, 54, 38}, 7, face);
        for (int e = 0; e < 2; e++) {
            const float cx = (float)(x + 17 + e * 28), cy = (float)(y + 18);
            if (mood == 2) g.line(cx - 7, cy + 3, cx, cy - 4, 2.4f, light), g.line(cx, cy - 4, cx + 7, cy + 3, 2.4f, light);
            else if (blink) g.fill({(int)cx - 7, (int)cy, 15, 2}, light);
            else g.circle(cx, cy, 10, hex(0x0A0A12)), g.circle(cx, cy, (float)(6 + pulse), hex(0x464C6E)), g.circle(cx, cy, 3 + (float)pulse / 2, hex(0xC8D2FF)), g.circle(cx - 2, cy - 2, 1.2f, light);
        }
        g.round({x + 25, y + 32, 12, mood == 2 ? 7 : 3}, 1, light);
    }
    void star_row(Gfx &g, int x, int y, int n, int size = 16) { for (int i = 0; i < 3; i++) g.icon(x + i * (size + 2), y, I_STAR, i < n ? hex(0xFFC53D) : th.press, size); }

    void home()
    {
        Rect r = ui.body();
        int done = 0;
        for (int i = 0; i < GV_LESSONS; i++) done += stars[i] > 0;
        const int hit = ui.list("home", r.top(162), 3, 54, hs, [&](int i, Rect q, bool on) {
            static const Icon I[] = {I_STAR, I_EYE, I_GROOVE};
            static const char *const N[] = {"Beat Quest", "Copy That Beat", "Studio"};
            const std::string v = i == 0 ? (done == GV_LESSONS ? "All 16 lessons done. Play any again" : done ? "Lesson " + std::to_string(std::min(GV_LESSONS, Q.unlocked + 0)) + " of 16" : "Learn to make beats, step by step") : i == 1 ? "Hear a beat and build it again" : name.empty() ? "Your own songs" : name;
            ui.row(q, on, I[i], N[i], v);
        });
        if (hit >= 0) tab = 0, tell(GV_Q_GO, (uint8_t)(hit == 0 ? QM_MAP : hit == 1 ? QM_CHALLENGE : QM_STUDIO));
        if (!ui.drawing) return;
        ui.g.hline(12, r.y + 2, ui.w - 24, th.line);
        ui.g.text(12, r.y + 12, GV_LEVEL_TITLES[Q.level % 6], F12B, th.text);
        const std::string x = std::to_string(Q.xp) + " points";
        ui.g.text(ui.w - 12 - text_w(x, F10), r.y + 14, x, F10, th.dim);
        const int span = Q.next_xp - Q.level_xp;
        ui.g.round({12, r.y + 34, ui.w - 24, 5}, 2, th.card);
        if (span > 0) ui.g.round({12, r.y + 34, std::max(5, (ui.w - 24) * std::min<int>(span, Q.xp - Q.level_xp) / span), 5}, 2, th.accent);
    }
    void map()
    {
        Rect r = ui.body(), b = r.top(32);
        if (ui.drawing) ui.g.fill(b, th.panel), ui.g.text_in({44, b.y, 200, b.h}, "Beat Quest", F12B, th.text);
        if (ui.icon_button(b.left(36), I_LEFT, "back")) { tell(GV_Q_GO, QM_HOME); return; }
        ui.first("map");
        const int hit = ui.list("map", r, GV_LESSONS, 38, ls, [&](int i, Rect q, bool on) {
            const bool open = i < Q.unlocked;
            ui.row(q, on, open ? stars[i] ? I_CHECK : I_PLAY : I_LOCK, std::to_string(i + 1) + ".  " + GV_LESSON_TITLES[i], GV_CHAPTERS[GV_LESSON_CHAPTER[i]]);
            if (ui.drawing && open) star_row(ui.g, q.r() - 66, q.y + 11, stars[i]);
        });
        if (hit >= 0) { if (hit < Q.unlocked) tab = 0, tell(GV_VIEW, 0), tell(GV_Q_START, (uint8_t)hit); else toast("Finish the ones before it first", I_LOCK); }
    }
    void done()
    {
        Rect r = ui.body();
        if (ui.drawing) {
            char g[sizeof Q.goal + 1] = {}, u[sizeof Q.unlock + 1] = {};
            memcpy(g, Q.goal, sizeof Q.goal), memcpy(u, Q.unlock, sizeof Q.unlock);
            ui.g.text_in({0, r.y + 14, ui.w, 24}, g, F16, th.text, CENTER);
            star_row(ui.g, ui.w / 2 - 51, r.y + 48, Q.stars, 32);
            ui.g.text_in({0, r.y + 90, ui.w, 18}, "+" + std::to_string(Q.xp_gain) + " points, " + GV_LEVEL_TITLES[Q.level % 6], F12B, th.accent, CENTER);
            if (*u) ui.g.text_in({0, r.y + 112, ui.w, 18}, u, F12, th.dim, CENTER);
        }
        ui.first("go");
        if (ui.button({ui.w / 2 - 70, r.b() - 86, 140, 36}, "Carry on", I_NONE, true)) tell(GV_Q_NEXT);
    }
    void listen()
    {
        if (!ui.drawing) return;
        Rect r = ui.body();
        ui.g.text_in({0, r.y + 16, ui.w, 24}, "Listen to the beat", F16, th.text, CENTER);
        ui.g.text_in({0, r.y + 42, ui.w, 18}, "Level " + std::to_string(Q.lesson + 1) + ". You'll build it again after this.", F12, th.dim, CENTER);
        const int x0 = 20, w = ui.w - 40;
        for (int i = 0; i < GV_BANDS; i++) { const int h = 4 + lvl[GV_TRACKS + 1 + i] * 80 / 255; ui.g.round({x0 + w * i / GV_BANDS + 1, r.y + 164 - h, w / GV_BANDS - 3, h}, 2, i * 100 / GV_BANDS < Q.progress ? th.accent : th.press); }
        for (int s = 0; s < 16; s++) ui.g.round({x0 + w * s / 16 + 1, r.y + 178, w / 16 - 3, 8}, 2, s == step ? th.text : (s / 4) & 1 ? th.panel : th.card);
    }

    void view() override
    {
        if (!heard) {
            if (ui.drawing) {
                const bool on = c1::status().online;
                ui.g.text_in({0, ui.h / 2 - 24, ui.w, 20}, !on ? "Core 1 isn't answering" : err == -ENOMEM ? "Core 1 hasn't enough memory free" : err == -EBUSY ? "Something else is using the speaker" : "Starting", F12, th.dim, CENTER);
            }
            return;
        }
        switch (Q.mode) {
            case QM_HOME: home(); break;
            case QM_MAP: map(); break;
            case QM_DONE: done(); break;
            case QM_CHALLENGE: if (Q.phase == QP_LISTEN) { listen(); break; } studio(); break;
            default: studio(); break;
        }
        menus();
    }

    // below: the knobs of the chosen sound, or Beep
    bool lower(Gfx &g) override
    {
        if (!heard) return false;
        g.fill(th.bg);
        if (Q.mode != QM_STUDIO && !(Q.mode == QM_LESSON && !talking() && sel() >= 0 && Q.lesson == 8)) {
            const bool dn = Q.mode == QM_DONE;
            beep(g, 14, 34, dn && Q.stars > 1 ? 2 : 0);
            std::string s = say;
            if (Q.mode == QM_HOME) s = "Hi, I'm Beep. Pick one with the arrows and Enter, or tap it.";
            else if (Q.mode == QM_MAP) s = "Pick a lesson. Three stars means no hints!";
            g.wrap({90, 16, LW - 98, 84}, s, F12, th.text);
            draw_line(g, Q.mode == QM_LESSON && !talking() ? "Tab: a hint    Fn Esc: leave" : Q.mode == QM_CHALLENGE ? "Enter: check    L: listen    Tab: a hint" : dn || talking() ? "Enter: carry on" : "Enter: choose    Del: back");
            return true;
        }
        const int t = sel();
        const Color c = track_color(t);
        g.fill({0, 0, LW, 20}, th.panel);
        g.fill({7, 5, 3, 10}, c);
        g.text_in({15, 0, 70, 20}, TN[t], F12B, th.text);
        g.text_in({80, 0, LW - 86, 20}, std::string(GV_KEY_NAMES[S.g.key % 12]) + " " + util::lower(GV_SCALE_NAMES[S.g.scale % SC_COUNT]) + ", " + GV_STYLE_NAMES[S.g.style % STYLE_COUNT] + ", " + std::to_string(S.g.bpm), F10, th.dim, RIGHT);
        for (int i = 0; i < GV_PARAMS; i++) {
            const int x = 15 + i * 30, y = 40, v = S.prm[t][i];
            const bool on = i == knob;
            g.ring((float)x, (float)y, 11, 3, th.press, 215, 505);
            g.ring((float)x, (float)y, 11, 3, on ? c : th.dim, 215, 215 + (float)std::max(1, v) * 290 / 127);
            const std::string n = std::to_string(v);
            if (on) g.mono(x - (int)n.size() * 2, y - 3, n, mono_font(0), th.text);
            std::string l = util::lower(gv_param_name(t, i));
            l[0] = (char)toupper(l[0]);
            g.mono(x - (int)l.size() * 2, y + 16, l, mono_font(0), on ? th.text : th.faint);
        }
        for (int i = 0; i < GV_BANDS; i++) { const int h = 1 + lvl[GV_TRACKS + 1 + i] * 32 / 255; g.fill({7 + i * 14, 102 - h, 11, h}, th.press); }
        for (int s = 0; s < GV_STEPS; s++) {
            const bool on = at(t, s).f & ST_ON;
            g.round({7 + s * 14, 106, 11, 11}, 2, s == step ? (on ? th.text : th.dim) : on ? c : (s / 4) & 1 ? th.panel : th.card);
        }
        draw_line(g, "Fn arrows: knobs   N: new beat   A to ': play");
        return true;
    }
    static void draw_line(Gfx &g, const char *s) { g.text(7, 121, s, F10, th.faint, LW - 10); }
    std::vector<Hint> hints() override { return {{"Space", "Play"}, {"Enter", "Record"}, {"Fn arrows", "Knobs"}, {"Ctrl S", "Save"}}; }
};
}  // namespace
TANDEM_APP(groove, "Groove", I_GROOVE, 0xFF5FA2, Groove, 20, 7, false, "Make beats, learn to make beats")
