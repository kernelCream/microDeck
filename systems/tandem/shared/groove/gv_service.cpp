#include "service.h"
#include "engine.h"
#include "plat.h"
#include "quest.h"
#include "song.h"
#include "wire.h"
#include <mutex>
#include <string.h>
#include <string>

namespace {
std::recursive_mutex s_mx;
groove::Out s_out;
bool s_open, s_fresh;
uint32_t s_meter, s_sum;
std::string s_said;
void send(uint8_t type, const void *p, size_t n) { if (s_out) s_out(type, p, n); }
}

namespace wire {
void send_global() { send(GV_GLOBAL, &song::S.g, sizeof song::S.g); }
void send_params() { send(GV_ALLPARAMS, song::S.prm, sizeof song::S.prm); }
void send_param(int t, int p) { const uint8_t m[3] = {(uint8_t)t, (uint8_t)p, song::S.prm[t][p]}; send(GV_PARAM, m, 3); }
void send_step(int p, int t, int s) { const gv_step_t &x = song::S.pat[p][t][s]; const uint8_t m[5] = {(uint8_t)p, (uint8_t)t, (uint8_t)s, x.f, x.n}; send(GV_STEP, m, 5); }
void send_pattern(int p)
{
    uint8_t m[1 + sizeof song::S.pat[0]];
    m[0] = (uint8_t)p;
    memcpy(m + 1, song::S.pat[p], sizeof song::S.pat[p]);
    send(GV_PATTERN, m, sizeof m);
}
void send_all()
{
    const uint8_t v[2] = {GV_VERSION, s_fresh};
    send(GV_HELLO, v, 2);
    send_global();
    for (int p = 0; p < GV_PATTERNS; p++) send_pattern(p);
    send_params();
}
void toast(const char *msg) { send(GV_TOAST, msg, strlen(msg)); }
void send_quest(const gv_quest_t &q) { send(GV_QUEST, &q, sizeof q); }
void send_ghost(const uint8_t *m, int n) { send(GV_GHOST, m, (size_t)n); }
void send_map(const uint8_t *stars, int n) { send(GV_MAP, stars, (size_t)n); }
void send_progress(const void *p, size_t n) { send(GV_PROGRESS, p, n); }
}  // namespace wire

namespace groove {
bool open(Out out)
{
    std::lock_guard<std::recursive_mutex> lk(s_mx);
    if (s_open) return true;
    if (!engine::open()) return false;
    s_out = out, s_fresh = true, s_said.clear();
    song::init();
    quest::init();
    s_open = true;
    wire::send_all();
    return true;
}

void close()
{
    std::lock_guard<std::recursive_mutex> lk(s_mx);
    if (!s_open) return;
    s_open = false;
    s_out = nullptr;
    engine::close();
}

void message(uint8_t type, const uint8_t *p, size_t n)
{
    std::lock_guard<std::recursive_mutex> lk(s_mx);
    if (!s_open) return;
    using song::S;
    gv_global_t &G = S.g;
    uint8_t d[4] = {};
    memcpy(d, p, n < 4 ? n : 4);
    const int t = d[0] & 7;
    switch (type) {
        case GV_REQ_SYNC: wire::send_all(); quest::resend(); s_said.clear(); break;
        case GV_TOGGLE: if (d[0] < GV_TRACKS && d[1] < GV_STEPS) song::toggle(d[0], d[1], n >= 3 ? d[2] : -1); break;
        case GV_SETSTEP: if (d[0] < GV_TRACKS && d[1] < GV_STEPS) { const gv_step_t st = {d[2], d[3]}; song::set_step(d[0], d[1], st); } break;
        case GV_CYCLE: if (d[0] < GV_TRACKS && d[1] < GV_STEPS) song::cycle_step(d[0], d[1]); break;
        case GV_SELECT: song::select(t); break;
        case GV_MUTE: song::mute(t); break;
        case GV_SOLO: song::solo(t); break;
        case GV_XY: G.fx_x = d[0] & 127, G.fx_y = d[1] & 127, G.fx_down = d[2]; break;
        case GV_TRANSPORT: song::transport(d[0]); break;
        case GV_SELPAT: song::queue_pattern(d[0]); break;
        case GV_DICE: song::dice(d[0] == 0xFF ? 0xFF : t); break;
        case GV_SETPARAM: if (d[0] < GV_TRACKS && d[1] < GV_PARAMS) song::set_param(d[0], d[1], d[2]); break;
        case GV_FX: engine::set_fx(d[0], d[1]); break;
        case GV_CLEAR: song::clear(d[0] == 0xFF ? 0xFF : t); break;
        case GV_TEMPO: G.bpm = d[0] < 60 ? 60 : d[0] > 200 ? 200 : d[0]; song::changed_global(); break;
        case GV_VIEW: quest::on_event(quest::EV_VIEW, d[0]); break;
        case GV_NOTE: song::live_note(t, d[1], d[2]); break;
        case GV_COPY: song::copy(); break;
        case GV_PASTE: if (!song::paste()) wire::toast("Copy a pattern first"); break;
        case GV_NEWSONG: s_fresh = false; song::new_song(d[0] % STYLE_COUNT); break;
        case GV_STYLE: song::apply_style(d[0], d[1]); break;
        case GV_SETG:
            if (d[0] == GS_KEY) G.key = d[1] % 12;
            else if (d[0] == GS_SCALE) G.scale = d[1] % SC_COUNT;
            else if (d[0] == GS_SWING) G.swing = d[1] > 100 ? 100 : d[1];
            else if (d[0] == GS_VOLUME) G.volume = d[1] > 100 ? 100 : d[1];
            else if (d[0] == GS_CHAIN) G.chain = d[1] & 7;
            song::changed_global();
            break;
        case GV_PUTPAT: if (n == 1 + sizeof S.pat[0]) song::put_pattern(p[0], p + 1); break;
        case GV_PUTREST:
            if (n == sizeof G + sizeof S.prm) { gv_global_t g; memcpy(&g, p, sizeof g); s_fresh = false; song::put_rest(g, p + sizeof g); }
            break;
        case GV_SAVED: quest::on_event(quest::EV_SAVE, 0); break;
        case GV_PUTPROG: quest::put_progress(p, n); break;
        case GV_Q_START: quest::start(d[0]); break;
        case GV_Q_NEXT: quest::next(); break;
        case GV_Q_GO: quest::go(d[0]); break;
        case GV_Q_HINT: quest::hint(); break;
        case GV_Q_CHECK: quest::check(); break;
        case GV_Q_LISTEN: quest::listen_again(); break;
        default: break;
    }
}

void tick()
{
    std::lock_guard<std::recursive_mutex> lk(s_mx);
    if (!s_open) return;
    static uint8_t was;
    engine::Event e;
    while (engine::next_event(&e)) {
        const uint8_t m[4] = {e.step, e.pattern, e.trig, e.accent};
        send(GV_PLAY, m, 4);
        if (e.pattern != was) was = e.pattern, wire::send_global();
    }
    quest::tick();
    const char *say = quest::coach_text();
    if (s_said != say) s_said = say, send(GV_COACH, say, strlen(say));
    const uint32_t now = plat::millis();
    if (now - s_meter >= 33) {
        s_meter = now;
        uint8_t m[GV_TRACKS + 1 + GV_BANDS];
        engine::levels(m);
        engine::spectrum(m + GV_TRACKS + 1);
        send(GV_METER, m, sizeof m);
    }
    if (now - s_sum >= 1000) { s_sum = now; const uint16_t c = gv_sum(&song::S); send(GV_SUM, &c, 2); }
}
}  // namespace groove
