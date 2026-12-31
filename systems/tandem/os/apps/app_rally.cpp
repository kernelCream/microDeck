// Rally: eight stages against the clock. The window is the road (rally/scene.h), Core 1 has the chart and the dials, the
// car is a thread of its own (rally/race.h), and so is what it sounds like.
#include "wm.h"
#include "core1.h"
#include "os.h"
#include "port.h"
#include "rally/scene.h"
#include "util.h"
#include "vfs.h"
#include <math.h>
#include <string.h>
#include <utility>

using namespace wm;

namespace {
using rally::Now;
using rally::Record;
using rally::STAGES;

struct Look { Icon icon; uint32_t color; const char *ground; };
const Look &look_of(int stage)
{
    static const Look L[] = {{I_TREE, 0x3CCB5A, "gravel"}, {I_SNOW, 0x5FB4FF, "snow"}, {I_SUN, 0xFFA02E, "sand"}, {I_TRAIL, 0x8A94AC, "tarmac"}};
    return L[STAGES[stage].theme & 3];
}
std::string facts(int stage)
{
    static const char *const T[] = {"flowing", "twisty", "technical", "very tight"};
    const auto &d = STAGES[stage];
    return std::string(d.country) + ", " + look_of(stage).ground + os::format(", %.1f km, ", d.length / 1000) + T[d.twist & 3];
}
const std::vector<const char *> CAMS = {"Behind", "Close behind", "Bonnet", "Bumper", "Helicopter"};

enum : int { F_LEFT = 1, F_RIGHT = 2, F_GAS = 4, F_BRAKE = 8 };
// What the window shares with its two helpers.
struct Shared {
    rally::Race race;
    rally::Chart chart;
    std::atomic<int> fingers{0}, alive{0};
    std::atomic<bool> sound{false};
    std::mutex mx;
    struct { float hz = 0, secs = 0, vol = 0; } beep;
};

int sound_main(Shared &s)
{
    rally::Synth *y = rally::synth_new();
    bool open = false;
    uint32_t tried = 0;
    int16_t b[160];
    while (!s.race.quit && !os::fatal_pending()) {
        if (!s.sound) {
            if (open) c1::pcm_close(false), open = false;
            tried = 0;
            port::yield_ms(20);
            continue;
        }
        if (!open) {
            if (tried && os::millis() - tried < 1500) { port::yield_ms(40); continue; }   // Groove has the speaker, or Core 1 is away
            tried = os::millis() | 1;
            open = c1::pcm_open(rally::SOUND_HZ);
            continue;
        }
        if (c1::pcm_queued() > rally::SOUND_HZ * 55 / 1000) { port::yield_ms(5); continue; }   // no more than that ahead: it has to fit what's seen
        { std::lock_guard<std::mutex> lk(s.mx); if (s.beep.secs > 0) rally::synth_beep(y, s.beep.hz, s.beep.secs, s.beep.vol), s.beep.secs = 0; }
        rally::synth_block(y, s.race.now(), false, b, 160);
        if (c1::pcm_write(b, 160) < 0) open = false;
    }
    if (open) c1::pcm_close(false);
    rally::synth_free(y);
    return 0;
}

std::atomic<bool> s_one{false};   // there's one stage in memory: whose it is, a Rally waits a moment for one that is closing

struct Rally : App {
    enum Page : uint8_t { HOME, STAGE, DRIVE, DONE } page = HOME;
    std::shared_ptr<Shared> s = std::make_shared<Shared>();
    rally::Scene scene;
    bool ok = false, mine = false;
    int tab = 0, stage = 0, cam = 0, imu = 0, pid = 0;
    ListState st;
    rally::Setup set;
    bool show_fps = false, eager = false;

    // ---- the drive
    bool pausing = false, touch = false;      // the pause menu is up; fingers drive, so their controls show
    Now was;
    int count_said = -1, knob = 0;
    const rally::PaceNote *note_said = nullptr;
    struct { std::string text, more; Color c = 0; uint32_t until = 0; } sign;
    uint32_t finished_at = 0, awake_at = 0, fps_at = 0;
    int frames = 0, fps = 0;
    Theme gl = {};                            // what lies on the picture wears the night

    // ---------------------------------------------------------------- starting and stopping
    static std::string key_of(int i) { return "rally.best." + std::to_string(i + 1); }
    void opened(const std::string &arg) override
    {
        for (int i = 0; i < 60 && !(mine = !s_one.exchange(true)); i++) if (os::check()) return; else port::yield_ms(20);
        if (!mine) return;
        gl = theme_as(true);
        gl.panel = hex(0x202A43), gl.press = hex(0x3A4667), gl.line = hex(0x39456A);
        set.help = (uint8_t)std::max(0, std::min(2, cfg::num("rally.help", 0))), set.manual = cfg::num("rally.gears", 0), set.ghost = cfg::num("rally.ghost", 1);
        set.sound = cfg::num("rally.sound", 1), set.tilt = (uint8_t)std::max(0, std::min(2, cfg::num("rally.tilt", 0)));
        cam = std::max(0, std::min((int)CAMS.size() - 1, cfg::num("rally.camera", 0))), show_fps = cfg::num("rally.fps", 0);
        stage = std::max(0, std::min(rally::NSTAGES - 1, cfg::num("rally.stage", 0)));
        for (int i = 0; i < rally::NSTAGES; i++) {
            Record r;
            if (sscanf(cfg::get(key_of(i).c_str()).c_str(), "%f %f %f", &r.t, &r.split[0], &r.split[1]) >= 1 && r.t > 0) s->race.record(i, r);
        }
        if (!open_to(stage)) stage = 0;
        st.sel = stage;
        const std::string home = os::self()->getenv("HOME");
        if (!home.empty()) {
            vfs::mkdir(home + "/.config"), vfs::mkdir(home + "/.config/rally");
            s->race.dir = home + "/.config/rally";
        }
        ok = scene.open();
        if (!ok) return;
        pid = os::self()->pid;
        Shared *p = s.get();
        s->race.look = [p, me = pid] {
            rally::Hands h;
            uint64_t k;
            if (!keys_held(me, &k)) return h;
            const int f = p->fingers;
            static const uint64_t L = 1ull << key_raw(','), R = 1ull << key_raw('/'), G = 1ull << key_raw(';') | 1ull << key_raw('a'), B = 1ull << key_raw('.') | 1ull << key_raw('s'), H = 1ull << key_raw('d');
            h.steer = (float)((k & R || f & F_RIGHT) - (k & L || f & F_LEFT));
            h.gas = k & G || f & F_GAS, h.brake = k & B || f & F_BRAKE, h.hand = k & H;
            return h;
        };
        s->race.built = [p] { p->chart.draw(); };
        s->race.setup(set);
        auto sh = s;
        s->alive = 2;
        if (os::spawn("rally-car", "rally-car", 16 * 1024, 0, [sh] { const int r = sh->race.run(); sh->alive--; return r; }) < 0) s->alive--;
        if (os::spawn("rally-sound", "rally-sound", 10 * 1024, 0, [sh] { const int r = sound_main(*sh); sh->alive--; return r; }) < 0) s->alive--;
        sensor();
        if (!arg.empty()) wanted(arg);
    }
    ~Rally() override
    {
        if (!mine) return;
        if (imu) c1::imu_close(imu);
        s->race.quit = true;
        while (s->alive > 0) port::yield_ms(5);   // the stage they use goes next
        scene.close();
        s_one = false;
    }
    void sensor()
    {
        if (set.tilt && !imu) { auto sh = s; imu = c1::imu_open([sh](const c1::Imu &i) { sh->race.tilt(i.a[0], i.a[2]); }); }
        if (!set.tilt && imu) c1::imu_close(imu), imu = 0;
    }
    void changed()   // a setting
    {
        cfg::set("rally.help", set.help), cfg::set("rally.gears", set.manual), cfg::set("rally.ghost", set.ghost), cfg::set("rally.sound", set.sound), cfg::set("rally.tilt", set.tilt);
        cfg::set("rally.camera", cam), cfg::set("rally.fps", show_fps);
        s->race.setup(set);
        sensor();
    }
    void wanted(const std::string &a)   // "rally 3", "rally pine"
    {
        int i = atoi(a.c_str()) - 1;
        for (int k = 0; i < 0 && k < rally::NSTAGES; k++) if (util::lower(STAGES[k].name).find(util::lower(a)) != std::string::npos) i = k;
        if (i >= 0 && i < rally::NSTAGES) show(i);
    }
    bool event(Event &e) override
    {
        if (e.t == Event::USER) { if (ok && page != DRIVE) wanted(e.s); return true; }
        if (page != DRIVE || ui.modal()) return false;
        if (e.t == Event::KEY) { touch = false; return false; }
        if (e.t != Event::DOWN && e.t != Event::MOVE && e.t != Event::UP) return false;
        // a finger or two on the controls; the picture is no place for swipes
        if (e.t == Event::DOWN) touch = true;
        int f = 0;
        if (e.t != Event::UP) for (int i = 0; i < 2; i++) {
            const int x = i ? e.x2 : e.x, y = i ? e.y2 : e.y;
            if (x >= 0 && y > ui.h * 2 / 5) f |= x < ui.w / 5 ? F_LEFT : x < ui.w / 2 ? F_RIGHT : x < ui.w * 4 / 5 ? F_BRAKE : F_GAS;
        }
        s->fingers = f;
        if (e.t == Event::DOWN) knob = pause_at().in(-6).has(e.x, e.y) ? 1 : camera_at().in(-6).has(e.x, e.y) ? 2 : 0;
        if (e.t == Event::UP) {   // (on the way up: the menu would take that for a tap beside it)
            const int k = std::exchange(knob, 0);
            if (k == 1 && pause_at().in(-12).has(e.x, e.y)) pause();
            if (k == 2 && camera_at().in(-12).has(e.x, e.y)) next_camera();
        }
        return true;
    }
    int period() override { return page == HOME ? 1000 : page == DRIVE ? 16 : 50; }
    bool tick() override
    {
        if (page == STAGE && eager && s->race.now().phase >= rally::P_READY) drive();
        return page != HOME && !(page == DRIVE && pausing);
    }

    // ---------------------------------------------------------------- going about
    bool open_to(int i) { return i < 2 || rally::medal_for(i - 1, s->race.record(i - 1).t) >= rally::MD_BRONZE; }
    void show(int i)
    {
        if (!open_to(i)) { toast(std::string("Bronze on ") + STAGES[i - 1].name + " opens it", I_LOCK); return; }
        if (s->race.now().stage != i || s->race.now().phase == rally::P_NONE) s->race.load(i);
        stage = st.sel = i;
        cfg::set("rally.stage", i);
        page = STAGE, covers = eager = false, ui.focus("Drive"), title(STAGES[i].name);
        ui.dirty = true;
    }
    void home() { page = HOME, covers = false, pausing = false, s->sound = false; s->race.pause(false); ui.focus("stages"), title("Rally"); ui.dirty = true; }
    void drive()
    {
        if (page != DRIVE) touch = !ui.keys;
        page = DRIVE, pausing = false, count_said = -1, note_said = nullptr, sign.until = 0, finished_at = 0;
        s->fingers = 0;
        s->race.go();
        was = s->race.now(), was.phase = rally::P_READY, was.split[0] = was.split[1] = 0;
        ui.dirty = true;
    }
    void pause()
    {
        const Now n = s->race.now();
        if (pausing || page != DRIVE) return;
        if (n.phase == rally::P_FINISHED) { done(); return; }
        pausing = true, s->fingers = 0, s->sound = false;
        s->race.pause(true);
        std::vector<std::string> v = {"Go on", "Start again", "Leave the stage"};
        std::vector<Icon> i = {I_PLAY, I_REFRESH, I_LEFT};
        if (n.phase == rally::P_RACE) v.push_back("Back on the road, +5 s"), i.push_back(I_TRAIL);
        ui.open_menu("pause", "Paused", v, i);
    }
    void done() { page = DONE, covers = false, s->sound = false, s->fingers = 0; ui.focus("Drive again"); ui.dirty = true; }
    void next_camera()
    {
        cam = (cam + 1) % (int)CAMS.size();
        cfg::set("rally.camera", cam);
        tell(CAMS[(size_t)cam]);
    }
    void tell(const std::string &t, const std::string &more = "", Color c = 0, int ms = 1600) { sign.text = t, sign.more = more, sign.c = c, sign.until = os::millis() + (uint32_t)ms; }
    void beep(float hz, float secs, float vol = 0.6f) { std::lock_guard<std::mutex> lk(s->mx); s->beep = {hz, secs, vol}; }
    static std::string gap(float d) { return os::format("%+.2f", d); }

    void watch(const Now &n, uint32_t now)   // what happened since the last picture: beeps and signs
    {
        using namespace rally;
        const bool going = n.phase == P_COUNTDOWN || n.phase == P_RACE;
        uint64_t k;
        if (going && !pausing && !keys_held(pid, &k)) { pause(); return; }   // another window, the menu, the screens off
        s->sound = set.sound && !pausing && n.phase >= P_COUNTDOWN;
        if (n.phase == P_COUNTDOWN) {
            const int c = (int)ceilf(n.countdown - 0.5f);
            if (c != count_said && c > 0 && c <= 3) beep(800, 0.15f);
            count_said = c;
        }
        if (n.phase == P_RACE && was.phase != P_RACE && was.phase != P_FINISHED) beep(1600, 0.4f), tell("Go", "", th.good, 900);
        const Record r = s->race.record(stage);
        for (int i = 0; i < 2; i++)
            if (n.split[i] > 0 && was.split[i] == 0 && n.phase == P_RACE) {
                const float d = n.split[i] - r.split[i];
                const bool cmp = r.t > 0 && r.split[i] > 0;
                tell(os::format("Split %d  ", i + 1) + clock_text(n.split[i]), cmp ? gap(d) : "", !cmp ? 0 : d < 0 ? gl.good : gl.bad, 3000), beep(1200, 0.12f);
            }
        if (n.resets != was.resets && n.runs == was.runs) tell("Back on the road", "+5 s", gl.warn, 2000);
        if (n.phase == P_FINISHED && was.phase == P_RACE) {
            finished_at = now;
            beep(1000, 0.6f);
            tell("Finish  " + clock_text(n.finish), n.best ? "New best" : "", gl.good, 4000);
            if (n.best) cfg::set(key_of(stage).c_str(), os::format("%.3f %.3f %.3f", r.t, r.split[0], r.split[1]));
        }
        if (n.phase == P_RACE) {   // a tick for a new note, higher for a tighter one
            const PaceNote *p;
            float d;
            if (next_notes(n.along, &p, &d, 1) && p != note_said && d < fmaxf(70, fabsf(n.car.speed) * 4.5f)) {
                note_said = p;
                if (p->dir || p->flags & (NF_JUMP | NF_CREST)) beep(p->grade <= 2 ? 1500 : p->grade <= 4 ? 1100 : 800, 0.05f, 0.3f);
            }
        }
        if (going && fabsf(n.car.speed) > 2 && now - awake_at > 1000) awake_at = now, stay_awake();   // tilted or held down, no key says so
        was = n;
        if (finished_at && now - finished_at > 3500) done();
    }

    // ---------------------------------------------------------------- the pages
    bool head(Rect &r, const char *t)
    {
        Rect b = r.top(34);
        if (ui.drawing) { ui.g.fill(b, th.panel); ui.g.hline(0, b.b() - 1, ui.w, th.line); ui.g.text_in({44, b.y, ui.w - 60, b.h}, t, F12B, th.text); }
        return ui.icon_button(b.left(38), I_LEFT, "back") || ui.back();
    }
    void view() override
    {
        covers = page == DRIVE, lower_every = page == DRIVE ? 125 : 0;
        if (!ok) { if (ui.drawing) ui.g.wrap({24, ui.h / 2 - 20, ui.w - 48, 60}, mine ? "There isn't enough memory for the stages. Close a window and open Rally again." : "Rally is already open in another window.", F12, th.dim); return; }
        const Now n = s->race.now();
        if (page != HOME && n.no_room) { home(); toast("Not enough memory: close a window first", I_WARNING); }
        switch (page) {
            case HOME: page_home(); break;
            case STAGE: page_stage(n); break;
            case DRIVE: page_drive(n); break;
            case DONE: page_done(n); break;
        }
    }

    void page_home()
    {
        Rect r = ui.body();
        ui.first("stages");
        ui.tabs(r.top(30), {"Stages", "Settings"}, &tab);
        if (tab) { page_settings(r); return; }
        const int hit = ui.list("stages", r, rally::NSTAGES, 40, st, [&](int i, Rect q, bool sel) {
            const bool open = open_to(i);
            const float t = s->race.record(i).t;
            const auto m = rally::medal_for(i, t);
            if (sel) ui.g.round(q.in(4, 1), RAD, th.sel);
            ui.row({q.x, q.y, q.w - (t > 0 ? 44 : 0), q.h}, sel, open ? look_of(i).icon : I_LOCK, STAGES[i].name, open ? facts(i) : std::string("Bronze on ") + STAGES[i - 1].name + " opens it", "", 0, open ? look_of(i).color : 0x4A5266);
            if (t <= 0) return;
            if (m) ui.g.icon(q.r() - 30, q.cy() - 15, I_MEDAL, hex(rally::medal_colour(m)));
            ui.g.text_in({q.r() - 74, q.cy() + (m ? 1 : -7), 60, 14}, rally::clock_text(t), F10, th.dim, RIGHT);
        });
        if (hit >= 0) show(hit);
    }

    void page_settings(Rect r)
    {
        Ui::Form f;
        int help = set.help, gears = set.manual, tilt = set.tilt, c = cam;
        ui.form_begin(f, "setup", r);
        ui.form_title(f, "Driving");
        bool ch = ui.form_choice(f, "Help from the car", &help, {"Full", "Brakes only", "None"});
        ch |= ui.form_choice(f, "Gears", &gears, {"Automatic", "By hand"});
        ch |= ui.form_choice(f, "Steer by tilting", &tilt, {"Off", "On", "The other way"});
        ch |= ui.form_toggle(f, "Ghost", &set.ghost, "Your best run drives along");
        ui.form_title(f, "Seeing and hearing");
        ch |= ui.form_choice(f, "Camera", &c, CAMS);
        ch |= ui.form_toggle(f, "Sound", &set.sound, "Engine, tyres and the co-driver's ticks");
        ch |= ui.form_toggle(f, "Pictures a second", &show_fps, "Shown in a corner while you drive");
        ui.form_title(f, "Times");
        if (ui.form_button(f, "Forget my times", false, th.bad)) ui.ask("forget", "Forget every time?", "The medals and the ghosts go too, and the later stages close again.", "Forget", true);
        ui.form_end(f);
        if (ui.agreed("forget")) {
            for (int i = 0; i < rally::NSTAGES; i++) s->race.record(i, Record()), cfg::set(key_of(i).c_str(), ""), vfs::unlink(s->race.ghost_file(i));
            if (s->race.now().stage >= 0) s->race.load(0);   // the ghost in memory
            st = ListState(), stage = 0;
            cfg::set("rally.stage", 0);
            toast("Forgotten", I_TRASH);
        }
        if (ch) set.help = (uint8_t)help, set.manual = gears, set.tilt = (uint8_t)tilt, cam = c, changed();
    }

    struct Fact { const char *name; std::string v; uint32_t ink; };   // ink: the colour of a medal before it, 0 none
    void cards(Rect r, const Fact *v, int n)
    {
        if (!ui.drawing) return;
        for (int i = 0; i < n; i++) {
            const Rect c = Rect{r.x + r.w * i / n, r.y, r.w * (i + 1) / n - r.w * i / n, r.h}.in(3, 0);
            ui.g.round(c, 9, th.card);
            if (v[i].ink && c.w > 62) {
                const int w = text_w(v[i].name, F10) + 18;
                ui.g.icon(c.cx() - w / 2 - 2, c.y + 6, I_MEDAL, hex(v[i].ink));
                ui.g.text(c.cx() - w / 2 + 17, c.y + 7, v[i].name, F10, th.dim);
            } else ui.g.text_in({c.x + 2, c.y + 7, c.w - 4, 14}, v[i].name, F10, v[i].ink ? hex(v[i].ink) : th.dim, CENTER);
            ui.g.text_in({c.x, c.y + 23, c.w, 18}, v[i].v, F12B, th.text, CENTER);
        }
    }
    void paint_car() { scene.livery = ACCENTS[std::max(0, cfg::num("look.accent", 0)) % ACCENT_N].dark; }   // its stripes are the colour you chose in Settings
    void strip(Rect r, const Now &n)   // the car on the road, slowly turning
    {
        if (!ui.drawing || r.h < 24) return;
        paint_car();
        if (n.phase >= rally::P_READY) scene.draw(ui.g, r, n, cam, true, os::millis());
        else ui.g.fill(r, th.card), ui.g.text_in(r, "Building the stage", F12, th.dim, CENTER);
    }
    void page_stage(const Now &n)
    {
        Rect r = ui.body();
        if (head(r, STAGES[stage].name)) { home(); return; }
        const Rect foot = r.bottom(42);
        ui.first("Drive");
        if (ui.button(Rect{foot.x + 8, foot.y + 2, foot.w - 16, 34}, "Drive", I_FLAG, true)) eager = true;
        if (eager && n.phase >= rally::P_READY && !ui.drawing) { drive(); return; }   // pressed while it's being built: tick() starts it
        const float *m = STAGES[stage].medal, best = s->race.record(stage).t;
        if (r.h > 100) {
            const Fact v[] = {{"Bronze", rally::clock_text(m[0]), rally::medal_colour(rally::MD_BRONZE)}, {"Silver", rally::clock_text(m[1]), rally::medal_colour(rally::MD_SILVER)},
                              {"Gold", rally::clock_text(m[2]), rally::medal_colour(rally::MD_GOLD)}, {"Platinum", rally::clock_text(m[3]), rally::medal_colour(rally::MD_PLATINUM)}};
            cards(r.bottom(50).in(5, 2), v, 4);
        }
        if (r.h > 40) {
            const Rect l = r.bottom(22);
            if (ui.drawing) {
                const std::string b = best > 0 ? "Best " + rally::clock_text(best) : "";
                ui.g.text_in({l.x + 12, l.y, l.w - 24 - text_w(b, F12B) - 8, l.h}, facts(stage), F12, th.dim);
                ui.g.text_in(l.in(12, 0), b, F12B, th.accent, RIGHT);
            }
        }
        strip(r, n);
    }
    void page_done(const Now &n)
    {
        Rect r = ui.body();
        if (head(r, STAGES[stage].name)) { home(); return; }
        const auto m = rally::medal_for(stage, n.finish);
        const Rect foot = r.bottom(42);
        const bool more = stage + 1 < rally::NSTAGES && open_to(stage + 1);
        ui.first("Drive again");
        const int bw = (ui.w - 24) / 2;
        if (ui.button({8, foot.y + 2, bw, 34}, "Drive again", I_REFRESH, true)) { drive(); return; }
        if (ui.button({16 + bw, foot.y + 2, bw, 34}, more ? "Next stage" : "Stages", more ? I_RIGHT : I_LEFT)) { if (more) show(stage + 1); else home(); return; }
        if (r.h > 100) {
            const float best = s->race.record(stage).t, *t = STAGES[stage].medal;
            const Fact v[] = {{"Your time", rally::clock_text(n.finish), 0}, {rally::medal_name(m), m ? rally::clock_text(t[m - 1]) : "-", m ? rally::medal_colour(m) : 0},
                              {n.best ? "New best" : "Best", rally::clock_text(best), 0}, {m < 4 ? rally::medal_name((rally::Medal)(m + 1)) : "Penalties", m < 4 ? gap(n.finish - t[m]) : os::format("%d s", (int)n.penalty), m < 4 ? rally::medal_colour((rally::Medal)(m + 1)) : 0}};
            cards(r.bottom(50).in(5, 2), v, 4);
        }
        strip(r, n);
        if (ui.drawing && m && r.h > 50) {   // the medal, over the picture
            const Rect b = {r.x + 10, r.y + 10, 44, 44};
            ui.g.shadow(b, 10, 5), ui.g.round(b, 10, gl.line), ui.g.round(b.in(1), 9, gl.panel);
            ui.g.icon_in(b, I_MEDAL, hex(rally::medal_colour(m)), 32);
        }
    }

    // ---------------------------------------------------------------- driving
    Rect pause_at() const { return {ui.w - 42, 6, 36, 36}; }
    Rect camera_at() const { return {6, 6, 36, 36}; }
    void slab(Rect r)
    {
        ui.g.shadow(r, 10, 5);
        ui.g.round(r, 10, gl.line);
        ui.g.round(r.in(1), 9, gl.panel);
    }
    static Color ink_of(const rally::PaceNote &p, const Theme &t) { return p.flags & rally::NF_FINISH ? t.good : p.dir && p.grade <= 2 ? t.bad : p.dir && p.grade <= 4 ? t.warn : t.text; }
    static std::string words(const rally::PaceNote &p)
    {
        using namespace rally;
        if (p.flags & NF_FINISH) return "Finish";
        if (!p.dir) return p.flags & NF_JUMP ? "Jump" : "Crest";
        return std::string(p.dir < 0 ? "Left" : "Right") + (p.grade ? " " + std::to_string(p.grade) : " hairpin");
    }
    static std::string warnings(const rally::PaceNote &p)
    {
        using namespace rally;
        std::string t;
        auto add = [&](int f, const char *w) { if (p.flags & f) t += (t.empty() ? "" : ", ") + std::string(w); };
        add(NF_TIGHTENS, "tightens"), add(NF_OPENS, "opens"), add(NF_LONG, "long"), add(NF_DONTCUT, "don't cut"), add(NF_CAUTION, "careful");
        if (p.dir) add(NF_JUMP, "jump"), add(NF_CREST, "crest");
        return t;
    }
    static void arrow(Gfx &g, float x, float y, const rally::PaceNote &p, Color c)   // the corner as it bends, 26 x 26 round (x, y)
    {
        using namespace rally;
        if (p.flags & NF_FINISH) { g.icon((int)x - 12, (int)y - 12, I_FLAG, c, 24); return; }
        const float d = p.dir;
        if (!p.dir) {   // over the top
            for (int i = 0; i < 8; i++) { auto h = [&](int k) { const float a = (float)k / 8 * 3.14159f; return -sinf(a) * 9; }; g.line(x - 11 + (float)i * 2.75f, y + 5 + h(i), x - 11 + (float)(i + 1) * 2.75f, y + 5 + h(i + 1), 2.6f, c); }
            if (p.flags & NF_JUMP) g.tri(x - 5, y - 6, x + 5, y - 6, x, y - 13, c);
            return;
        }
        static const float TURN[] = {180, 118, 92, 72, 52, 34, 20, 0};
        const float a = TURN[p.grade & 7] * 0.0174533f, r = p.grade ? 9 : 5;
        // up, round a bend, and on
        float px = x - d * (p.grade > 3 ? 3 : 6), py = y + 11, dir = 0;
        auto go = [&](float n) { const float qx = px + sinf(dir) * n * d, qy = py - cosf(dir) * n; g.line(px, py, qx, qy, 3, c); px = qx, py = qy; };
        go(p.grade ? 7 : 11);
        for (int i = 0; i < 6; i++) dir += a / 6, go(r * a / 6);
        go(p.grade ? 3 : 5);
        const float sx = sinf(dir) * d, sy = -cosf(dir);
        g.tri(px + sx * 7, py + sy * 7, px - sy * 5.5f, py + sx * 5.5f, px + sy * 5.5f, py - sx * 5.5f, c);
    }
    void page_drive(const Now &n)
    {
        const uint32_t now = os::millis();
        if (!ui.drawing) {
            if (pausing) {
                int i;
                if (ui.picked("pause", &i)) {
                    pausing = false;
                    if (i == 1) { drive(); return; }
                    if (i == 2) { home(); return; }
                    if (i == 3) s->race.back_on_road();
                    s->race.pause(false);
                }
                return;
            }
            if (ui.back()) { pause(); return; }
            if (n.phase == rally::P_FINISHED && ui.key(K_ENTER)) { done(); return; }
            if (ui.ev.t == Event::KEY && ui.ev.key.repeat) return;
            if (ui.plain('w')) next_camera();
            if (ui.plain('r') && n.phase == rally::P_RACE) s->race.back_on_road();
            if (set.manual && ui.plain('e')) s->race.shift(1);
            if (set.manual && ui.plain('q')) s->race.shift(-1);
            if (ui.plain('m')) set.manual = !set.manual, changed(), tell(set.manual ? "Gears by hand" : "Automatic gears", set.manual ? "E up, Q down" : "", gl.dim);
            if (ui.plain('t')) set.tilt = set.tilt ? 0 : 1, changed(), tell(set.tilt ? "Steer by tilting" : "Steer with the keys", "", gl.dim);
            return;
        }
        if (pausing && !ui.modal() && !ui.answered()) pausing = false, s->race.pause(false);   // closed without choosing: on it goes
        watch(n, now);
        if (page != DRIVE) { ui.dirty = true; ui.g.fill(th.bg); return; }
        if (n.phase < rally::P_READY) { ui.g.fill(th.bg); return; }
        paint_car();
        scene.draw(ui.g, ui.body(), n, cam, false, now);
        frames++;
        if (now - fps_at >= 1000) fps = (int)((uint32_t)frames * 1000 / std::max<uint32_t>(1, now - fps_at)), frames = 0, fps_at = now;
        if (show_fps) ui.g.text(8, ui.h - 20, os::format("%d a second, %.0f ms", fps, scene.ms), F10, 0xFFFF);
        if (!pausing) over_picture(n, now);
    }
    void over_picture(const Now &n, uint32_t now)
    {
        using namespace rally;
        Gfx &g = ui.g;
        const PaceNote *p;
        float d;
        const int mid = ui.w / 2;
        if ((n.phase == P_RACE || n.phase == P_COUNTDOWN) && next_notes(n.along, &p, &d, 1) && d < fmaxf(160, fabsf(n.car.speed) * 7)) {
            const std::string w = words(*p), more = warnings(*p);
            const int tw = std::max(text_w(w, F16), text_w(more, F10)), bw = std::min(tw + 58, ui.w - (touch ? 92 : 12));
            const Rect b = {mid - bw / 2, 6, bw, 40};
            slab(b);
            arrow(g, (float)b.x + 23, (float)b.cy(), *p, ink_of(*p, gl));
            if (more.empty()) g.text_in({b.x + 44, b.y, b.w - 50, b.h}, w, F16, gl.text);
            else g.text(b.x + 44, b.y + 3, w, F16, gl.text, b.w - 50), g.text(b.x + 44, b.y + 23, more, F10, gl.dim, b.w - 50);
        }
        if (n.phase == P_COUNTDOWN) {
            const int c = (int)ceilf(n.countdown - 0.5f);
            const Rect b = {mid - 36, ui.h / 2 - 40, 72, 72};
            if (c > 0 && c <= 3) slab(b), g.text_in(b, std::to_string(c), F48, gl.text, CENTER);
        } else if (sign.until && (int32_t)(sign.until - now) > 0) {
            const int gapw = sign.more.empty() ? 0 : 10, tw = text_w(sign.text, F12B) + gapw + text_w(sign.more, F12B);
            const Rect b = {mid - tw / 2 - 14, 52, tw + 28, 28};
            slab(b);
            g.text_in(b.in(14, 0), sign.text, F12B, sign.more.empty() && sign.c ? sign.c : gl.text);
            g.text_in(b.in(14, 0), sign.more, F12B, sign.c ? sign.c : gl.dim, RIGHT);
        }
        if (!touch) return;
        auto glass = [&](Rect r, bool down) { g.round(r, 10, down ? gl.accent : gl.panel, down ? 22 : 17); };   // the road shows through
        glass(pause_at(), false), g.icon_in(pause_at(), I_PAUSE, 0xFFFF);
        glass(camera_at(), false), g.icon_in(camera_at(), I_CAMERA, 0xFFFF);
        const int f = s->fingers, bw = std::min(54, ui.w / 5 - 8), y = ui.h - 12 - bw;
        const struct { int bit, x; Icon i; } B[] = {{F_LEFT, 8, I_LEFT}, {F_RIGHT, 16 + bw, I_RIGHT}, {F_BRAKE, ui.w - 16 - 2 * bw, I_DOWN}, {F_GAS, ui.w - 8 - bw, I_UP}};
        for (auto &b : B) { const Rect r = {b.x, y, bw, bw}; glass(r, f & b.bit); g.icon_in(r, b.i, 0xFFFF, bw >= 40 ? 24 : 16); }
    }

    // ---------------------------------------------------------------- Core 1: the chart, the clock, the dials
    bool lower(Gfx &g) override
    {
        using namespace rally;
        if (page != DRIVE || !ok) return false;
        const Now n = s->race.now();
        if (n.phase < P_READY) return false;
        g.fill(th.bg);
        const Rect m = {6, 6, Chart::W, Chart::W};
        const Chart &c = s->chart;
        g.round_blit(m, 8, c.px - (m.y * Chart::W + m.x), Chart::W);   // (it reads as if the picture were as large as the screen)
        const Rect all = g.clip;
        g.clip = m;
        float x, y;
        if (n.ghost) c.at(n.ghost_at.x, n.ghost_at.z, &x, &y), g.circle((float)m.x + x, (float)m.y + y, 2.8f, hex(0x9BE0FF));
        c.at(n.car.pos.x, n.car.pos.z, &x, &y), x += (float)m.x, y += (float)m.y;
        const float h = n.car.heading_deg() * 0.0174533f, sx = sinf(h), sy = -cosf(h);
        for (int k = 0; k < 2; k++) { const float q = k ? 1 : 1.45f; g.tri(x + sx * 7 * q, y + sy * 7 * q, x - sx * 4 * q - sy * 4.5f * q, y - sy * 4 * q + sx * 4.5f * q, x - sx * 4 * q + sy * 4.5f * q, y - sy * 4 * q - sx * 4.5f * q, k ? hex(0x4F9BFF) : (Color)0xFFFF); }
        g.clip = all;
        // how far along
        const Stage &st = g_stage;
        const float len = st.finish_s - st.start_s, p = fmaxf(0, fminf(1, (n.along - st.start_s) / len));
        const Rect bar = {m.x, m.b() + 10, m.w, 5};
        g.round(bar, 2, th.press);
        if (p > 0.03f) g.round({bar.x, bar.y, (int)((float)bar.w * p), bar.h}, 2, th.accent);
        for (int i = 0; i < 2; i++) g.fill({bar.x + (int)((st.split_s[i] - st.start_s) / len * (float)bar.w), bar.y - 2, 2, bar.h + 4}, n.split[i] > 0 ? th.accent : th.faint);
        g.text_in({m.x, bar.b() + 1, m.w, 14}, os::format("%.1f km to go", fmaxf(0, st.finish_s - n.along) / 1000), F10, th.dim);
        // the clock, and how it compares
        const int lx = m.r() + 12, w = LW - lx - 8;
        const Record best = s->race.record(n.stage);
        g.text(lx, 2, clock_text(n.phase == P_FINISHED ? n.finish : n.phase == P_RACE ? n.t + n.penalty : 0), F34, n.phase == P_FINISHED ? th.good : th.text);
        const int last = n.split[1] > 0 ? 1 : n.split[0] > 0 ? 0 : -1;
        if (n.phase == P_FINISHED && n.best) g.text(lx, 43, "New best", F12B, th.good);
        else if (n.phase != P_FINISHED && last >= 0 && best.t > 0 && best.split[last] > 0) { const float q = n.split[last] - best.split[last]; g.text(lx, 43, os::format("Split %d", last + 1), F12, th.dim), g.text(lx + 46, 43, gap(q), F12B, q < 0 ? th.good : th.bad); }
        else if (best.t > 0) g.text(lx, 43, "Best " + clock_text(best.t), F12, th.dim);
        if (n.penalty > 0) g.text_in({lx, 43, w, F12.h}, os::format("+%d s", (int)n.penalty), F12B, th.warn, RIGHT);
        // speed, gear, revs
        const std::string v = std::to_string((int)fabsf(n.car.kmh()));
        const int vw = g.text(lx, 61, v, F20, th.text);
        g.text(lx + vw + 5, 70, "km/h", F10, th.dim);
        const float rev = fminf(1, n.car.rpm / REDLINE);
        const Rect gb = {LW - 34, 61, 26, 26};
        const bool change = set.manual && rev > 0.93f;
        g.round(gb, RAD, change ? th.bad : set.manual ? th.sel : th.card);
        g.text_in(gb, n.car.gear < 0 ? "R" : !n.car.gear ? "N" : std::to_string(n.car.gear), F16, change ? th.on_accent : th.text, CENTER);
        const Rect rb = {lx, 92, w, 6};
        g.round(rb, 3, th.press);
        g.round({rb.x, rb.y, std::max(6, (int)((float)w * rev)), rb.h}, 3, rev > 0.92f ? th.bad : rev > 0.8f ? th.warn : th.accent);
        // the co-driver
        const PaceNote *q[2];
        float d[2];
        const int k = n.phase == P_RACE || n.phase == P_COUNTDOWN ? next_notes(n.along, q, d, 2) : 0;
        if (k) {
            std::string t = words(*q[0]);
            const std::string far = d[0] > 0 ? os::format("%d m", (int)d[0] / 5 * 5) : "Now";
            g.text(lx, 101, t, F12B, ink_of(*q[0], th));
            g.text_in({lx, 101, w, F12B.h}, far, F12, th.dim, RIGHT);
            std::string more = warnings(*q[0]);
            if (k > 1 && d[1] - d[0] < 35) more = "into " + util::lower(words(*q[1])) + (more.empty() ? "" : ", " + more);
            g.text(lx, 117, more, F10, th.dim, w);
        } else if (n.car.damage > 0.05f) g.text(lx, 101, os::format("Damage %d%%", (int)(n.car.damage * 100)), F12, th.warn);
        return true;
    }
    std::vector<Hint> hints() override
    {
        if (page == HOME && tab) return {{"arrows", "Move, change"}, {"Enter", "Choose"}, {"Alt 1 2", "Pages"}};
        if (page == HOME) return {{"arrows", "Choose a stage"}, {"Enter", "Open it"}, {"Alt 1 2", "Stages, settings"}};
        if (page == DONE) return {{"Enter", "Drive again"}, {"/", "The other button"}, {"Del", "Stages"}};
        return {{", /", "Steer"}, {"A S", "Gas, brake"}, {"D", "Handbrake"}, {"W R", "Camera, back on the road"}, {"M T", "Gears by hand, tilt"}, {"Del", "Pause, back"}};
    }
};
}  // namespace
TANDEM_APP(rally, "Rally", I_CAR, 0xF2453D, Rally, 20, 8, false, "Eight rally stages against the clock and your own ghost")
