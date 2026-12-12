#include "game.h"
#include "sound.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#ifdef ESP_PLATFORM
#include "nvs.h"
#include "esp_random.h"
#else
static inline uint32_t esp_random() { return (uint32_t)rand() * 2654435761u; }
#endif

namespace game {
using namespace phys;

uint8_t lamp[LAMP_COUNT];
uint8_t gi = 15;
float spinner;
Hi hi[5];
Settings S;

namespace {

Table *T;
Mode s_mode = M_ATTRACT;
bool s_paused;
float s_t;                 // seconds since power on

// the game
uint32_t s_score, s_last_score;
int s_ball, s_extra;
// this ball
int s_bonus, s_bonus_x;
bool s_lanes[3];
int s_skill_lane;
float s_skill_t;           // time left for the skill shot
bool s_launched;
float s_save_t;            // ball save left
int s_bumps;
bool s_super_jets;
bool s_stand[2];
float s_super_spin_t;
float s_spin_v, s_spin_last;
int s_orbit_side = -1;
float s_orbit_t, s_combo_t;
int s_combo;
float s_orbit_hot[2];      // an inlane lights the other side's orbit for double
float s_drop_reset_t;
bool s_lock_lit;
int s_locks;
bool s_mb;
int s_jackpot;
int s_hole_ball = -1;
float s_hole_t, s_hole_hold;
int s_hole_visits;
bool s_eb_given;
int s_pending_launch;
float s_launch_t;
float s_danger;
bool s_tilted;
float s_flash[LAMP_COUNT];
float s_bonus_t;
int s_bonus_step;
float s_over_t;
float s_flasher_show;      // big events: the flashers strobe
int s_rank = -1;

// the score display
pb_dmd_t s_dmd;
bool s_dmd_dirty = true;
struct Msg { char text[28], sub[28]; uint8_t mode; float t; int prio; };
Msg s_msg;
float s_msg_t;
float s_attract_t;
int s_attract_page;

pb_pop_t s_pops[8];
int s_pop_r, s_pop_w;

const float DROP_X = 106;

float frand() { return (esp_random() & 0xFFFF) / 65536.0f; }

void show(const char *text, const char *sub, int mode, float secs, int prio = 1)
{
    if (s_msg_t > 0 && prio < s_msg.prio) return;
    strncpy(s_msg.text, text ? text : "", sizeof s_msg.text - 1);
    s_msg.text[sizeof s_msg.text - 1] = 0;
    strncpy(s_msg.sub, sub ? sub : "", sizeof s_msg.sub - 1);
    s_msg.sub[sizeof s_msg.sub - 1] = 0;
    s_msg.mode = (uint8_t)mode;
    s_msg.prio = prio;
    s_msg_t = secs;
    s_dmd.frame++;
    s_dmd_dirty = true;
}
void fmt_num(char *b, int n, uint32_t v)
{
    char t[16];
    snprintf(t, sizeof t, "%u", (unsigned)v);
    int l = (int)strlen(t), k = 0;
    for (int i = 0; i < l && k < n - 1; i++) {
        b[k++] = t[i];
        if ((l - i - 1) % 3 == 0 && i < l - 1 && k < n - 1) b[k++] = ',';
    }
    b[k] = 0;
}
void pop(float x, float y, int value, int color)
{
    if (y > PB_TOP_H) return;
    pb_pop_t &p = s_pops[s_pop_w & 7];
    p.x = (int16_t)x; p.y = (int16_t)y; p.value = value; p.color = (uint8_t)color;
    s_pop_w++;
    if (s_pop_w - s_pop_r > 8) s_pop_r = s_pop_w - 8;
}
void add(int points, int bonus = 0)
{
    if (s_tilted || s_mode != M_PLAY) return;
    s_score += points;
    s_bonus += bonus;
    s_dmd_dirty = true;
}
void flash(int l, float secs) { s_flash[l] = secs; }

// ---------------------------------------------------------------- balls
void start_ball()
{
    s_bonus = 0; s_bonus_x = 1;
    memset(s_lanes, 0, sizeof s_lanes);
    s_skill_lane = (int)(frand() * 3) % 3;
    s_skill_t = 0;
    s_launched = false;
    s_save_t = 0;
    s_bumps = 0; s_super_jets = false;
    memset(s_stand, 0, sizeof s_stand);
    s_super_spin_t = 0;
    s_orbit_side = -1; s_combo = 0;
    s_orbit_hot[0] = s_orbit_hot[1] = 0;
    s_danger = 0;
    s_tilted = false;
    T->tilted = false;
    gi = 15;
    T->reset_drops();
    T->add_ball_plunger();
    char b[28];
    snprintf(b, sizeof b, "BALL %d", s_ball);
    show(b, s_extra ? "SHOOT AGAIN" : "PULL BACK: SPACE", DMD_TEXT, 2.0f, 2);
    sound::music(sound::T_PLAY);
}
void launch_next(float delay)
{
    s_pending_launch++;
    if (s_launch_t <= 0) s_launch_t = delay;
}
void end_ball()
{
    s_mb = false;
    s_mode = M_BONUS;
    s_bonus_t = 1.2f;
    s_bonus_step = 0;
    sound::music(sound::T_OFF);
}
void game_over()
{
    s_mode = M_OVER;
    s_over_t = 3;
    s_last_score = s_score;
    char b[28];
    fmt_num(b, sizeof b, s_score);
    show("GAME OVER", b, DMD_TEXT, 3, 3);
    sound::play(sound::S_GAMEOVER);
    sound::music(sound::T_OFF);
    s_rank = -1;
    for (int i = 0; i < 5; i++) if (s_score > hi[i].score) { s_rank = i; break; }
}
void start_multiball()
{
    s_mb = true;
    s_locks = 0;
    s_lock_lit = false;
    s_jackpot = 50000;
    show("MULTIBALL", "SHOOT THE BLACK HOLE", DMD_BLINK, 3, 3);
    sound::play(sound::S_MULTIBALL);
    sound::music(sound::T_MULTIBALL);
    s_flasher_show = 2.5f;
    s_save_t = fmaxf(s_save_t, 12);
    launch_next(0.8f);
    launch_next(0.8f);
}

// ---------------------------------------------------------------- the black hole
void hole_award(int b)
{
    s_hole_ball = b;
    s_hole_t = 0;
    s_hole_visits++;
    add(2500, 500);
    sound::play(sound::S_HOLE_IN);
    flash(LAMP_HOLE, 1.5f);
    char v[28];
    if (s_mb) {
        fmt_num(v, sizeof v, (uint32_t)s_jackpot);
        add(s_jackpot);
        show("JACKPOT", v, DMD_BLINK, 2.5f, 3);
        pop(PB_SAUCER_X, PB_SAUCER_Y - 20, s_jackpot, 1);
        s_jackpot += 25000;
        sound::play(sound::S_JACKPOT);
        s_flasher_show = 2;
        s_hole_hold = 1.2f;
        return;
    }
    if (s_lock_lit) {
        s_locks++;
        s_lock_lit = false;
        T->reset_drops();
        sound::play(sound::S_LOCK);
        if (s_locks >= 2) { s_hole_hold = 1.6f; start_multiball(); return; }
        show("BALL LOCKED", "HIT THE TARGETS AGAIN", DMD_TEXT, 2.5f, 3);
        s_hole_hold = 1.8f;
        return;
    }
    // a mystery
    s_hole_hold = 1.6f;
    sound::play(sound::S_MYSTERY);
    float r = frand();
    if (!s_eb_given && s_hole_visits >= 4 && r < 0.25f) {
        s_eb_given = true;
        s_extra++;
        show("EXTRA BALL", "", DMD_BLINK, 2.5f, 3);
        sound::play(sound::S_EXTRA);
        s_flasher_show = 1.5f;
    } else if (r < 0.3f) { add(25000); show("MYSTERY", "25,000", DMD_TEXT, 2, 2); pop(PB_SAUCER_X, PB_SAUCER_Y - 20, 25000, 3); }
    else if (r < 0.5f) { add(10000); show("MYSTERY", "10,000", DMD_TEXT, 2, 2); pop(PB_SAUCER_X, PB_SAUCER_Y - 20, 10000, 3); }
    else if (r < 0.65f && s_bonus_x < 5) { s_bonus_x++; snprintf(v, sizeof v, "BONUS %dX", s_bonus_x); show("MYSTERY", v, DMD_TEXT, 2, 2); }
    else if (r < 0.78f) { s_save_t = 15; show("MYSTERY", "BALL SAVE 15 SEC", DMD_TEXT, 2, 2); }
    else if (r < 0.9f) { s_lock_lit = true; show("MYSTERY", "LOCK IS LIT", DMD_TEXT, 2, 2); }
    else { s_super_spin_t = 25; show("MYSTERY", "SUPER SPINNER", DMD_TEXT, 2, 2); }
}

// ---------------------------------------------------------------- the lamps
void lamps(float dt)
{
    for (float &f : s_flash) if (f > 0) f -= dt;
    float t = s_t;
    auto blink = [&](float hz) { return fmodf(t * hz, 1.f) < 0.5f ? 15 : 0; };
    auto pulse = [&](float hz) { return (uint8_t)(7 + 8 * sinf(t * hz * 6.283f)); };
    memset(lamp, 0, sizeof lamp);
    if (s_mode == M_ATTRACT || s_mode == M_OVER || s_mode == M_ENTRY) {   // a lamp show
        for (int i = 1; i < LAMP_COUNT; i++) {
            float ph = t * 1.6f - i * 0.17f;
            float v = 0.5f + 0.5f * sinf(ph * 3.0f);
            lamp[i] = (uint8_t)(v * v * 15);
        }
        lamp[LAMP_DROP0] = lamp[LAMP_DROP1] = lamp[LAMP_DROP2] = 0;
        lamp[LAMP_FLASH0] = (fmodf(t, 4) < 0.08f) ? 15 : 0;
        lamp[LAMP_FLASH1] = (fmodf(t + 2, 4) < 0.08f) ? 15 : 0;
        gi = 15;
        return;
    }
    for (int i = 0; i < 3; i++) {
        lamp[LAMP_LANE0 + i] = s_lanes[i] ? 15 : (s_skill_t > 0 && i == s_skill_lane) ? blink(6) : 0;
        lamp[LAMP_DROP0 + i] = T->drop_down[i] ? 15 : 0;
        lamp[LAMP_BUMP0 + i] = s_super_jets ? pulse(1.2f) : 3;
    }
    lamp[LAMP_DROPS] = s_mb ? 0 : s_lock_lit ? 0 : pulse(0.8f);
    lamp[LAMP_LOCK] = s_lock_lit ? blink(3) : (s_locks ? 15 : 0);
    lamp[LAMP_JACKPOT] = s_mb ? blink(5) : 0;
    lamp[LAMP_MYSTERY] = (!s_mb && !s_lock_lit) ? pulse(0.6f) : 0;
    lamp[LAMP_HOLE] = s_mb ? blink(4) : s_lock_lit ? pulse(1.5f) : 5;
    lamp[LAMP_LORB] = s_orbit_hot[0] > 0 ? blink(5) : s_combo_t > 0 ? blink(2) : 4;
    lamp[LAMP_RORB] = s_orbit_hot[1] > 0 ? blink(5) : s_combo_t > 0 ? blink(2) : 4;
    lamp[LAMP_SPIN] = s_super_spin_t > 0 ? blink(4) : 0;
    lamp[LAMP_STAND0] = s_stand[0] ? 15 : 0;
    lamp[LAMP_STAND1] = s_stand[1] ? 15 : 0;
    for (int i = 0; i < 4; i++) lamp[LAMP_X2 + i] = s_bonus_x >= i + 2 ? 15 : 0;
    lamp[LAMP_EB] = s_extra ? 15 : 0;
    lamp[LAMP_SHOOT] = !s_launched ? blink(2) : 0;
    lamp[LAMP_B_AGAIN] = s_save_t > 0 ? blink(s_save_t < 3 ? 8 : 3) : (s_extra ? 15 : 0);
    lamp[LAMP_B_INL] = s_orbit_hot[1] > 0 ? 15 : 0;
    lamp[LAMP_B_INR] = s_orbit_hot[0] > 0 ? 15 : 0;
    if (s_flasher_show > 0) {
        s_flasher_show -= dt;
        int k = (int)(s_flasher_show * 10);
        lamp[LAMP_FLASH0] = (k & 1) ? 15 : 0;
        lamp[LAMP_FLASH1] = (k & 1) ? 0 : 15;
    }
    for (int i = 0; i < LAMP_COUNT; i++)
        if (s_flash[i] > 0) lamp[i] = (i == LAMP_HOLE) ? blink(10) : 15;
    if (s_tilted) { memset(lamp, 0, sizeof lamp); gi = 4; }
    else gi = 15;
}

// ---------------------------------------------------------------- the score display
void dmd_tick(float dt)
{
    if (s_msg_t > 0) {
        s_msg_t -= dt;
        if (s_msg_t <= 0) { s_dmd.frame++; s_dmd_dirty = true; }
    }
    pb_dmd_t d = s_dmd;
    d.score = s_mode == M_ATTRACT ? s_last_score : s_score;
    d.ball = (uint8_t)s_ball;
    d.balls = (uint8_t)S.balls;
    if (s_msg_t > 0) {
        d.mode = s_msg.mode;
        memcpy(d.text, s_msg.text, sizeof d.text);
        memcpy(d.sub, s_msg.sub, sizeof d.sub);
    } else if (s_mode == M_ATTRACT) {
        s_attract_t -= dt;
        if (s_attract_t <= 0) { s_attract_page = (s_attract_page + 1) % 8; s_attract_t = 2.6f; d.frame++; }
        int p = s_attract_page;
        d.mode = DMD_TEXT;
        d.sub[0] = 0;
        if (p == 0) { strcpy(d.text, "NEBULA"); d.mode = DMD_BIG; }
        else if (p == 1) { strcpy(d.text, "PRESS SPACE"); strcpy(d.sub, "TO PLAY"); d.mode = DMD_TWO; }
        else if (p <= 6) {
            const Hi &h = hi[p - 2 < 5 ? p - 2 : 0];
            char n[16];
            fmt_num(n, sizeof n, h.score);
            snprintf(d.text, sizeof d.text, p == 2 ? "GRAND CHAMPION" : "HIGH SCORE %d", p - 1);
            snprintf(d.sub, sizeof d.sub, "%s  %s", h.name, n);
            d.mode = DMD_TWO;
        } else {
            char n[16];
            fmt_num(n, sizeof n, s_last_score);
            strcpy(d.text, "LAST GAME");
            strcpy(d.sub, n);
            d.mode = DMD_TWO;
        }
    } else {
        d.mode = DMD_SCORE;
        d.text[0] = d.sub[0] = 0;
    }
    if (memcmp(&d, &s_dmd, sizeof d) != 0) { s_dmd = d; s_dmd_dirty = true; }
}

void load()
{
#ifdef ESP_PLATFORM
    nvs_handle_t h;
    bool ok = false;
    if (nvs_open("pinball", NVS_READONLY, &h) == ESP_OK) {
        size_t n = sizeof S;
        ok = nvs_get_blob(h, "set", &S, &n) == ESP_OK && n == sizeof S && S.magic == 0x50425331;
        n = sizeof hi;
        if (nvs_get_blob(h, "hi", hi, &n) != ESP_OK || n != sizeof hi) hi[0].score = 0;
        nvs_close(h);
    }
    if (!ok) {
#endif
        S.magic = 0x50425331;
        S.gap_mm = PB_DEF_GAP_MM; S.off_mm = PB_DEF_OFF_MM;
        S.volume = 8; S.music = 5; S.balls = 3; S.speed = 1; S.tilt_sense = 1;
#ifdef ESP_PLATFORM
    }
#endif
#ifdef ESP_PLATFORM
    // The screens' fit is the deck's, as lined up in Rollaway (its G screen): the same screens, the same
    // gap and offset. (Its settings: magic "ROL2", then the gap and the offset, floats.)
    S.gap_mm = PB_DEF_GAP_MM; S.off_mm = PB_DEF_OFF_MM;
    if (nvs_open("rollaway", NVS_READONLY, &h) == ESP_OK) {
        uint8_t b[64];
        size_t n = sizeof b;
        if (nvs_get_blob(h, "set", b, &n) == ESP_OK && n >= 12) {
            uint32_t m;
            float g, o;
            memcpy(&m, b, 4); memcpy(&g, b + 4, 4); memcpy(&o, b + 8, 4);
            if (m == 0x524F4C32 && g >= 0 && g < 60 && o > -30 && o < 30) { S.gap_mm = g; S.off_mm = o; }
        }
        nvs_close(h);
    }
#endif
    if (hi[0].score == 0) {
        static const char *N[5] = {"NEB", "ULA", "SOL", "ION", "ORB"};
        static const uint32_t V[5] = {1500000, 1000000, 750000, 500000, 250000};
        for (int i = 0; i < 5; i++) { memcpy(hi[i].name, N[i], 4); hi[i].score = V[i]; }
    }
}

}  // namespace

// ---------------------------------------------------------------- the outside
void save_settings()
{
#ifdef ESP_PLATFORM
    nvs_handle_t h;
    if (nvs_open("pinball", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "set", &S, sizeof S);
    nvs_set_blob(h, "hi", hi, sizeof hi);
    nvs_commit(h);
    nvs_close(h);
#endif
}
float gravity() { static const float G[3] = {900, 1150, 1450}; return G[S.speed % 3]; }   // (units/s^2: 1 unit = a real table's mm)

void init(Table *t)
{
    T = t;
    load();
    T->g = gravity();
    s_mode = M_ATTRACT;
    s_last_score = 0;
    s_attract_t = 0;
}
Mode mode() { return s_mode; }
bool paused() { return s_paused; }
void pause(bool p) { s_paused = p; }
uint32_t score() { return s_score; }
static volatile bool s_pend, s_start_req;
static Msg s_pmsg;
void message(const char *text, const char *sub, float secs)   // (from another task: shown on the next tick)
{
    strncpy(s_pmsg.text, text ? text : "", sizeof s_pmsg.text - 1);
    strncpy(s_pmsg.sub, sub ? sub : "", sizeof s_pmsg.sub - 1);
    s_pmsg.t = secs;
    s_pend = true;
}
const pb_dmd_t &dmd() { return s_dmd; }
bool dmd_changed() { bool d = s_dmd_dirty; s_dmd_dirty = false; return d; }
bool next_pop(pb_pop_t *p)
{
    if (s_pop_r == s_pop_w) return false;
    *p = s_pops[s_pop_r & 7];
    s_pop_r++;
    return true;
}
int entry_rank() { return s_rank; }
void entry_done(const char *name)
{
    if (s_rank >= 0) {
        for (int i = 4; i > s_rank; i--) hi[i] = hi[i - 1];
        memset(hi[s_rank].name, 0, 4);
        strncpy(hi[s_rank].name, name, 3);
        hi[s_rank].score = s_last_score;
        save_settings();
    }
    s_rank = -1;
    s_mode = M_ATTRACT;
    s_attract_page = 1;
    s_attract_t = 2.6f;
    sound::music(sound::T_ATTRACT);
}

void start_game() { s_start_req = true; }
static void do_start_game()
{
    for (int i = 0; i < PB_MAXBALLS; i++) T->ball[i].mode = BM_OFF;
    T->g = gravity();
    s_score = 0;
    s_ball = 1;
    s_extra = 0;
    s_locks = 0; s_lock_lit = false; s_mb = false;
    s_hole_visits = 0; s_eb_given = false;
    s_pending_launch = 0;
    s_hole_ball = -1;
    s_mode = M_PLAY;
    s_msg_t = 0;
    sound::play(sound::S_START);
    start_ball();
}

void nudge(float k)
{
    if (s_mode != M_PLAY || s_tilted) return;
    float before = s_danger;
    s_danger += k * (S.tilt_sense == 0 ? 0.6f : S.tilt_sense == 2 ? 1.5f : 1.0f);
    if (s_danger > 4.0f) {
        s_tilted = true;
        T->tilted = true;
        T->flip(0, false); T->flip(1, false);
        show("TILT", "", DMD_BLINK, 4, 5);
        sound::play(sound::S_TILT);
        sound::music(sound::T_OFF);
    } else if (s_danger > 2.4f && before <= 2.4f) {
        show("DANGER", "", DMD_BLINK, 1.5f, 4);
        sound::play(sound::S_WARN);
    }
}

void on_event(const Event &e)
{
    float vol;
    switch (e.type) {
        case EV_FLIP:
            sound::play(e.a ? sound::S_FLIP_UP : sound::S_FLIP_DOWN, e.a ? 1.0f : 0.55f);
            if (e.a && s_mode == M_PLAY && !s_tilted) {   // lane change
                bool l0 = s_lanes[0], l1 = s_lanes[1], l2 = s_lanes[2];
                if (e.b == 0) { s_lanes[0] = l1; s_lanes[1] = l2; s_lanes[2] = l0; }
                else { s_lanes[0] = l2; s_lanes[1] = l0; s_lanes[2] = l1; }
            }
            return;
        case EV_FLIPHIT:
            sound::play(sound::S_HIT_FLIP, fminf(1, e.v / 1400), 0.9f + e.v / 6000);
            return;
        case EV_HIT:
            if (e.b == 99) { sound::play(sound::S_LAUNCH, fminf(1, e.v / 1500)); return; }
            if (e.b == 98) { sound::play(sound::S_HOLE_OUT, 0.6f); return; }
            vol = fminf(1, e.v / 1600);
            if (e.a == 200) sound::play(sound::S_BALLHIT, vol);
            else if (e.a == MAT_RAIL || e.a == MAT_DROP) sound::play(sound::S_HIT_RAIL, vol, 0.85f + frand() * 0.3f);
            else if (e.a != MAT_BUMPER && e.a != MAT_SLING) sound::play(sound::S_HIT_RUBBER, vol);
            return;
        case EV_LAUNCH:
            if (s_mode == M_PLAY && !s_launched) {
                s_launched = true;
                s_skill_t = 6;
                s_save_t = 12;
            }
            return;
        default: break;
    }
    if (s_mode != M_PLAY) {   // attract mode: the table still makes its noises
        if (e.type == EV_BUMPER) sound::play(sound::S_BUMPER, 0.7f);
        if (e.type == EV_SLING) sound::play(sound::S_SLING, 0.7f);
        if (e.type == EV_SAUCER) { T->eject(e.b, -260, 400); }
        return;
    }
    switch (e.type) {
        case EV_BUMPER: {
            int pts = s_super_jets ? 2500 : 500;
            add(pts, 50);
            sound::play(sound::S_BUMPER, 1.0f, s_super_jets ? 1.25f : 1.0f);
            flash(LAMP_BUMP0 + e.b, 0.12f);
            pop(PB_BUMPERS[e.b][0], PB_BUMPERS[e.b][1] - 30, pts, s_super_jets ? 1 : 0);
            if (++s_bumps == 25 && !s_super_jets) {
                s_super_jets = true;
                show("SUPER JETS", "BUMPERS 2,500", DMD_BLINK, 2.5f, 2);
                sound::play(sound::S_SUPER);
                s_flasher_show = 1.0f;
            }
            break;
        }
        case EV_SLING:
            add(110, 10);
            sound::play(sound::S_SLING);
            flash(LAMP_SLING0 + e.b, 0.1f);
            break;
        case EV_DROP:
            add(750, 300);
            sound::play(sound::S_DROP);
            pop(DROP_X + 20, PB_DROPS[e.b][0], 750, 0);
            if (T->drop_down[0] && T->drop_down[1] && T->drop_down[2]) {
                if (s_mb) { add(25000); show("TARGET BONUS", "25,000", DMD_TEXT, 2, 2); }
                else if (!s_lock_lit) { s_lock_lit = true; add(15000); show("LOCK IS LIT", "SHOOT THE BLACK HOLE", DMD_BLINK, 2.5f, 2); sound::play(sound::S_LOCK, 0.8f); }
                else { add(15000); show("TARGETS", "15,000", DMD_TEXT, 1.5f, 1); }
                flash(LAMP_DROPS, 0.8f);
                s_drop_reset_t = 1.4f;
            }
            break;
        case EV_STANDUP:
            add(2000, 200);
            sound::play(sound::S_STANDUP);
            flash(LAMP_STAND0 + e.b, 0.3f);
            s_stand[e.b] = true;
            if (s_stand[0] && s_stand[1]) {
                s_stand[0] = s_stand[1] = false;
                s_super_spin_t = 25;
                show("SUPER SPINNER", "1,000 A SPIN", DMD_BLINK, 2.5f, 2);
                sound::play(sound::S_SUPER);
            }
            break;
        case EV_SAUCER:
            if (s_hole_ball >= 0 && s_hole_ball != e.b) T->eject(s_hole_ball, -260, 420);   // (multiball: one at a time)
            hole_award(e.b);
            break;
        case EV_DRAIN: case EV_LOST: {
            int left = T->balls_in_play();
            if (left > 0) {
                if (s_mb && left <= 1 && s_pending_launch == 0) {
                    s_mb = false;
                    show("MULTIBALL OVER", "", DMD_TEXT, 2, 2);
                    sound::music(sound::T_PLAY);
                }
                break;
            }
            if (s_pending_launch != 0) break;
            if (s_save_t > 0 && !s_tilted) {
                show("BALL SAVED", "", DMD_BLINK, 2, 4);
                sound::play(sound::S_SAVE);
                s_save_t = 0;
                T->add_ball_plunger();
                s_pending_launch = -1;   // fire it from the shooter lane in a moment
                s_launch_t = 0.9f;
                break;
            }
            sound::play(sound::S_DRAIN);
            end_ball();
            break;
        }
        case EV_SWITCH: {
            int sw = e.a;
            if (sw >= SW_LANE0 && sw <= SW_LANE2) {
                int i = sw - SW_LANE0;
                add(1000, 100);
                if (s_skill_t > 0 && i == s_skill_lane) {
                    add(25000);
                    show("SKILL SHOT", "25,000", DMD_BLINK, 2.5f, 3);
                    sound::play(sound::S_SKILL);
                    pop(PB_LANE_X[i], 150, 25000, 1);
                    s_flasher_show = 1.0f;
                } else sound::play(sound::S_LANE, 0.7f, 1 + i * 0.12f);
                s_skill_t = 0;
                if (!s_lanes[i]) {
                    s_lanes[i] = true;
                    if (s_lanes[0] && s_lanes[1] && s_lanes[2]) {
                        memset(s_lanes, 0, sizeof s_lanes);
                        if (s_bonus_x < 5) {
                            s_bonus_x++;
                            char b[28];
                            snprintf(b, sizeof b, "BONUS %dX", s_bonus_x);
                            show(b, "", DMD_BLINK, 2, 2);
                        } else { add(25000); show("LANES", "25,000", DMD_TEXT, 2, 2); }
                        add(10000);
                        sound::play(sound::S_LANES_DONE);
                        for (int k = 0; k < 4; k++) flash(LAMP_X2 + k, 0.6f);
                    }
                }
            } else if (sw == SW_SPINNER) {
                s_spin_v = fminf(12, fabsf(e.v) / 70);
                s_skill_t = 0;
            } else if (sw == SW_LORB_BOT || sw == SW_RORB_BOT) {
                int side = sw == SW_LORB_BOT ? 0 : 1;
                if (e.v < 0) { s_orbit_side = side; s_orbit_t = 2.5f; }   // going up
                else if (s_orbit_side == 1 - side && s_orbit_t > 0) {    // came round and down the other side
                    s_orbit_side = -1;
                    int k = s_combo_t > 0 ? ++s_combo : (s_combo = 1);
                    int pts = 5000 * k * (s_orbit_hot[1 - side] > 0 ? 2 : 1);
                    add(pts, 1000);
                    char b[28], v[16];
                    fmt_num(v, sizeof v, pts);
                    snprintf(b, sizeof b, k > 1 ? "COMBO ORBIT %dX" : "ORBIT", k);
                    show(b, v, DMD_TEXT, 2, 2);
                    sound::play(sound::S_ORBIT, 1, 1 + 0.08f * (k > 6 ? 6 : k));
                    pop(side ? 538 : 40, 260, pts, 2);
                    s_combo_t = 6;
                    s_orbit_hot[0] = s_orbit_hot[1] = 0;
                    if (k == 5) { add(50000); show("COMET", "50,000", DMD_BLINK, 2.5f, 3); s_flasher_show = 1.5f; sound::play(sound::S_SUPER); }
                }
            } else if (sw == SW_INLANE_L || sw == SW_INLANE_R) {
                add(500, 100);
                int other = sw == SW_INLANE_L ? 1 : 0;   // light the far orbit
                s_orbit_hot[other] = 7;
                sound::play(sound::S_LANE, 0.4f, 0.8f);
            } else if (sw == SW_GATE && e.v < 0) {
                sound::play(sound::S_CLICK, 0.5f);
            }
            break;
        }
        default: break;
    }
}

void tick(float dt)
{
    s_t += dt;
    if (s_pend) { s_pend = false; show(s_pmsg.text, s_pmsg.sub, DMD_TEXT, s_pmsg.t, 9); }
    if (s_start_req) { s_start_req = false; do_start_game(); }
    if (s_paused) return;
    lamps(dt);
    dmd_tick(dt);
    // the spinner turns down; every half turn scores
    if (s_spin_v > 0.05f) {
        spinner += s_spin_v * dt;
        s_spin_v *= expf(-dt * 1.3f);
        if (floorf(spinner * 2) != floorf(s_spin_last * 2)) {
            add(s_super_spin_t > 0 ? 1000 : 150, 20);
            sound::play(sound::S_SPIN, 0.5f, s_super_spin_t > 0 ? 1.3f : 1.0f);
        }
    } else s_spin_v = 0;
    s_spin_last = spinner;
    if (s_mode == M_PLAY) {
        if (s_skill_t > 0) s_skill_t -= dt;
        if (s_launched && s_save_t > 0) s_save_t -= dt;
        if (s_orbit_t > 0) s_orbit_t -= dt;
        if (s_combo_t > 0) s_combo_t -= dt;
        for (float &h : s_orbit_hot) if (h > 0) h -= dt;
        if (s_super_spin_t > 0) s_super_spin_t -= dt;
        s_danger = fmaxf(0, s_danger - dt * 0.8f);
        if (s_drop_reset_t > 0) {
            s_drop_reset_t -= dt;
            if (s_drop_reset_t <= 0) { T->reset_drops(); sound::play(sound::S_DROP_RESET); }
        }
        // the black hole lets go
        if (s_hole_ball >= 0) {
            s_hole_t += dt;
            if (s_hole_t >= s_hole_hold) {
                T->eject(s_hole_ball, -250 - frand() * 40, 390 + frand() * 60);
                sound::play(sound::S_HOLE_OUT);
                flash(LAMP_FLASH1, 0.12f);
                s_hole_ball = -1;
            }
        }
        // balls waiting to be fired from the shooter lane
        if (s_launch_t > 0) {
            s_launch_t -= dt;
            if (s_launch_t <= 0) {
                if (s_pending_launch == -1) {   // a saved ball, already sitting on the plunger
                    s_pending_launch = 0;
                    T->autolaunch(0.75f);
                } else if (s_pending_launch > 0) {
                    if (!T->ball_on_plunger()) T->add_ball_plunger();
                    T->autolaunch(0.6f + frand() * 0.3f);
                    s_pending_launch--;
                    if (s_pending_launch > 0) s_launch_t = 1.1f;
                }
            }
        }
        // a tilted ball: wait for it to drain
        if (s_tilted && T->balls_in_play() == 0 && s_pending_launch <= 0) end_ball();
    } else if (s_mode == M_BONUS) {
        s_bonus_t -= dt;
        if (s_bonus_t <= 0) {
            char b[28], v[16];
            switch (s_bonus_step) {
                case 0:
                    fmt_num(v, sizeof v, s_tilted ? 0 : (uint32_t)s_bonus);
                    show("BONUS", v, DMD_TWO, 1.2f, 5);
                    s_bonus_t = 1.2f;
                    sound::play(sound::S_BONUS_TICK);
                    break;
                case 1:
                    snprintf(b, sizeof b, "X %d", s_bonus_x);
                    show("MULTIPLIER", b, DMD_TWO, 1.0f, 5);
                    s_bonus_t = 1.0f;
                    sound::play(sound::S_BONUS_TICK, 1, 1.2f);
                    break;
                case 2: {
                    uint32_t tot = s_tilted ? 0 : (uint32_t)s_bonus * s_bonus_x;
                    s_mode = M_PLAY;   // (so add() counts)
                    add((int)tot);
                    s_mode = M_BONUS;
                    fmt_num(v, sizeof v, tot);
                    show("TOTAL BONUS", v, DMD_TWO, 1.4f, 5);
                    s_bonus_t = 1.4f;
                    sound::play(sound::S_BONUS_TICK, 1, 1.5f);
                    break;
                }
                default:
                    s_tilted = false;
                    T->tilted = false;
                    if (s_extra > 0) { s_extra--; s_mode = M_PLAY; start_ball(); show("SHOOT AGAIN", "SAME PLAYER", DMD_BLINK, 2.5f, 3); sound::play(sound::S_EXTRA, 0.6f); }
                    else if (s_ball < S.balls) { s_ball++; s_mode = M_PLAY; start_ball(); }
                    else game_over();
                    return;
            }
            s_bonus_step++;
        }
    } else if (s_mode == M_OVER) {
        s_over_t -= dt;
        if (s_over_t <= 0) {
            if (s_rank >= 0) { s_mode = M_ENTRY; sound::play(sound::S_EXTRA); }
            else { s_mode = M_ATTRACT; sound::music(sound::T_ATTRACT); }
        }
    } else if (s_mode == M_ATTRACT) {
        // the attract mode keeps balls off the table
    }
}

}  // namespace game
