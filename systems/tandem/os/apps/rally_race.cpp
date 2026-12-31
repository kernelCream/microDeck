// Rally's race (rally/race.h).
#include "rally/race.h"
#include "os.h"
#include "port.h"
#include "vfs.h"
#include <math.h>
#include <string.h>
#include <algorithm>

namespace rally {

Trial g_trial;

namespace {
constexpr float DT = 0.002f;
constexpr int GHZ = 6;
constexpr size_t GMAX = 3200;                  // almost 9 minutes
constexpr uint32_t GMAGIC = 0x32474C52;        // "RLG2"
struct GhostHead { uint32_t magic, seed, n; float t; };

inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
float approach(float v, float to, float rate, float dt)
{
    const float d = to - v, step = rate * dt;
    return fabsf(d) < step ? to : v + (d > 0 ? step : -step);
}
}  // namespace

// ---------------------------------------------------------------- medals, notes, times
Medal medal_for(int st, float t)
{
    if (t <= 0 || st < 0 || st >= NSTAGES) return MD_NONE;
    for (int m = 3; m >= 0; m--) if (t <= STAGES[st].medal[m]) return (Medal)(m + 1);
    return MD_NONE;
}
const char *medal_name(Medal m) { static const char *const N[] = {"No medal", "Bronze", "Silver", "Gold", "Platinum"}; return N[m]; }
uint32_t medal_colour(Medal m) { static const uint32_t C[] = {0x7A8296, 0xD08A4E, 0xB9C2D0, 0xFFC93C, 0x8FE3F2}; return C[m]; }
std::string clock_text(float t, int digits)
{
    const float unit = digits == 1 ? 10 : 100;
    const int k = (int)(fmaxf(t, 0) * unit + 0.5f), u = (int)unit;
    return os::format(digits == 1 ? "%d:%02d.%d" : "%d:%02d.%02d", k / u / 60, k / u % 60, k % u);
}
int next_notes(float along, const PaceNote **out, float *dist, int n)
{
    const Stage &st = g_stage;
    int k = 0;
    for (int i = 0; i < st.nnotes && k < n; i++) {
        const PaceNote &p = st.notes[i];
        if (p.s + fminf(p.len, 25.0f) < along) continue;   // passed (a corner stays while you're in it)
        out[k] = &p, dist[k++] = p.s - along;
    }
    return k;
}

// ---------------------------------------------------------------- asked for, from any thread
Now Race::now() { std::lock_guard<std::mutex> lk(mx_); return now_; }
void Race::load(int s) { std::lock_guard<std::mutex> lk(mx_); ask_ = {}; ask_.load = s; now_.phase = P_LOADING, now_.stage = s, now_.no_room = false; }
void Race::go() { std::lock_guard<std::mutex> lk(mx_); ask_.go = true, ask_.pause = 0; if (now_.phase >= P_READY) now_.phase = P_COUNTDOWN, now_.countdown = 3.5f, now_.paused = false; }
void Race::pause(bool on) { std::lock_guard<std::mutex> lk(mx_); ask_.pause = on; }
void Race::back_on_road() { std::lock_guard<std::mutex> lk(mx_); ask_.back = true; }
void Race::shift(int d) { std::lock_guard<std::mutex> lk(mx_); ask_.shift = d; }
void Race::setup(const Setup &s) { std::lock_guard<std::mutex> lk(mx_); if (s.tilt != set_.tilt) level_ = true; set_ = s; }
Setup Race::setup() { std::lock_guard<std::mutex> lk(mx_); return set_; }
void Race::record(int i, const Record &r) { std::lock_guard<std::mutex> lk(mx_); if (i >= 0 && i < STAGE_MAX) rec_[i] = r; }
Record Race::record(int i) { std::lock_guard<std::mutex> lk(mx_); return i >= 0 && i < STAGE_MAX ? rec_[i] : Record(); }
void Race::level() { level_ = true; }
void Race::tilt(float ax, float az)
{
    if (!tilted_.exchange(true)) { ax_ = ax, az_ = az; return; }
    ax_ = ax_ + (ax - ax_) * 0.35f, az_ = az_ + (az - az_) * 0.35f;
}
std::string Race::ghost_file(int i) const { return dir + os::format("/stage%d.ghost", i + 1); }

// ---------------------------------------------------------------- the ghost
bool Race::pose(float t, Pose *p) const
{
    const float f = t * GHZ;
    const int i = (int)f;
    if (t < 0 || i + 1 >= (int)played_.size()) return false;   // it has finished
    const float k = f - (float)i;
    const GhostStep &a = played_[(size_t)i], &b = played_[(size_t)i + 1];
    auto mid = [&](int u, int v, float unit) { return ((float)u + (float)(v - u) * k) / unit; };
    p->x = mid(a.x, b.x, 8), p->z = mid(a.z, b.z, 8), p->y = mid(a.y, b.y, 16);
    p->hdg = ((float)a.hdg + (float)(int16_t)(b.hdg - a.hdg) * k) / 65536.0f * 360.0f;
    p->pitch = mid(a.pitch, b.pitch, 1), p->roll = mid(a.roll, b.roll, 1);
    return true;
}
void Race::load_ghost()
{
    played_.clear();
    std::string d;
    GhostHead h;
    if (dir.empty() || vfs::read_file(ghost_file(stage_), &d) || d.size() < sizeof h) return;
    memcpy(&h, d.data(), sizeof h);
    if (h.magic != GMAGIC || h.seed != STAGES[stage_].seed || h.n < 2 || h.n > GMAX || d.size() != sizeof h + h.n * sizeof(GhostStep)) return;
    if (record(stage_).t <= 0) return;   // the times were wiped: so was it
    played_.resize(h.n);
    memcpy(played_.data(), d.data() + sizeof h, h.n * sizeof(GhostStep));
}
void Race::save_ghost()   // once the car stands still: writing takes a moment
{
    if (!unsaved_) return;
    unsaved_ = false;
    if (dir.empty() || played_.size() < 2) return;
    const GhostHead h = {GMAGIC, STAGES[stage_].seed, (uint32_t)played_.size(), finish_};
    std::string d((const char *)&h, sizeof h);
    d.append((const char *)played_.data(), played_.size() * sizeof(GhostStep));
    const std::string p = ghost_file(stage_), t = p + "~";
    if (vfs::write_file(t, d) || vfs::rename(t, p)) vfs::unlink(t);
}

// ---------------------------------------------------------------- hands on the wheel
void Race::controls(const Setup &s, const Hands &h, float dt)
{
    const float v = fabsf(car_.speed), slide = fabsf(car_.drift_angle);
    // full lock is for slow corners: at speed a key gives less, unless the car slides and needs all of it
    float lock = fmaxf(1.0f / (1 + v * v / 900.0f), fminf(1, slide / 30));
    if (s.help == HELP_NONE) lock = fmaxf(lock, 0.55f);
    const float rate = 2.4f + 3.0f / (1 + v * 0.1f);
    const bool back = h.steer == 0 || h.steer * steer_ < 0;
    steer_ = approach(steer_, h.steer * lock, back ? rate * 1.6f : rate, dt);
    tilt_ = 0;
    if (s.tilt && tilted_) {
        const float a = atan2f(ax_, az_);
        if (level_.exchange(false)) level_at_ = a;
        float d = a - level_at_;
        if (d > 3.14159f) d -= 6.28319f;
        if (d < -3.14159f) d += 6.28319f;
        const float t = d / (35 * 3.14159f / 180);   // that far over is full lock
        tilt_ = fabsf(t) < 0.04f ? 0 : clampf(t, -1, 1) * (s.tilt == 2 ? -1.0f : 1.0f);
    }
    float steer = clampf(steer_ + tilt_, -1, 1);
    if (s.help == HELP_FULL && v > 5 && slide > 6) steer = clampf(steer + car_.drift_angle / 55.0f * 0.5f, -1, 1);   // into the slide, a little
    gas_ = approach(gas_, h.gas ? 1.0f : 0.0f, h.gas ? 6.0f : 10.0f, dt);
    brake_ = approach(brake_, h.brake ? 1.0f : 0.0f, h.brake ? 7.0f : 12.0f, dt);
    in_.steer = steer, in_.throttle = gas_, in_.brake = brake_, in_.handbrake = h.hand ? 1.0f : 0.0f;
}

// ---------------------------------------------------------------- the race
void Race::place(float s)
{
    const RoadPt p = g_stage.at(s);
    car_.place(p.x, p.z, g_stage.heading_at(s));
    along_ = s, across_ = 0, lost_ = 0;
}

void Race::step(const Setup &s)
{
    in_.abs = s.help != HELP_NONE, in_.tcs = s.help == HELP_FULL, in_.manual = s.manual;
    Input c = in_;
    if (g_trial.pilot && phase_ == P_RACE) {
        g_trial.pilot(car_, robot_, along_, DT);
        c = robot_, c.abs = in_.abs, c.tcs = in_.tcs;
    }
    if (phase_ == P_READY) c.throttle = c.steer = 0, c.brake = c.handbrake = 1, c.neutral = true;
    if (phase_ == P_COUNTDOWN) {   // held on the line, the engine revs freely
        c.brake = c.handbrake = 1, c.neutral = true;
        if ((countdown_ -= DT) <= 0) phase_ = P_RACE, t_ = 0, car_.gear = 1, rec_next_ = 0, made_.clear();
    }
    if (phase_ == P_FINISHED) c.throttle = 0, c.brake = 0.4f;
    car_.step(DT, c);
    in_.shift = c.shift;   // the car takes it when it can
    if (phase_ == P_RACE) {
        t_ += DT;
        if (made_.size() < GMAX && t_ >= rec_next_) {
            rec_next_ += 1.0f / GHZ;
            made_.push_back({(int16_t)lrintf(car_.pos.x * 8), (int16_t)lrintf(car_.pos.z * 8), (int16_t)lrintf(car_.pos.y * 16), (uint16_t)lrintf(car_.heading_deg() / 360.0f * 65536),
                             (int8_t)lrintf(clampf(car_.pitch_deg(), -127, 127)), (int8_t)lrintf(clampf(car_.roll_deg(), -127, 127))});
        }
    }
    if (++ticks_ % 10) return;   // the rest 50 times a second
    RoadHit r;
    if (g_stage.road(car_.pos.x, car_.pos.z, &r)) {
        if (fabsf(r.s - along_) < 30) along_ = r.s;   // cutting across a switchback doesn't skip it
        across_ = r.d;
    } else across_ = 99;
    if (phase_ != P_RACE) return;
    for (int k = 0; k < 2; k++) if (split_[k] == 0 && along_ >= g_stage.split_s[k]) split_[k] = t_ + penalty_;
    if (along_ >= g_stage.finish_s) {
        finish_ = t_ + penalty_;
        phase_ = P_FINISHED;
        std::lock_guard<std::mutex> lk(mx_);
        Record &b = rec_[stage_];
        best_ = b.t <= 0 || finish_ < b.t;
        if (best_) b.t = finish_, b.split[0] = split_[0], b.split[1] = split_[1], played_ = made_, unsaved_ = true;
        return;
    }
    lost_ = fabsf(across_) > 28 ? lost_ + 0.02f : 0;
    if (lost_ > 2 || car_.stuck_time > 3) place(fmaxf(g_stage.start_s - 6, along_ - 4)), penalty_ += RESET_COSTS, resets_++;
}

void Race::work()
{
    decltype(ask_) a;
    {
        std::lock_guard<std::mutex> lk(mx_);
        a = ask_, ask_ = {};
        if (a.load >= 0) phase_ = P_LOADING;   // now() has said so since it was asked
    }
    if (a.load >= 0) {
        save_ghost();   // the last stage's
        stage_ = a.load;
        g_stage.release();
        no_room_ = !g_stage.build(stage_);
        made_.clear(), made_.reserve(no_room_ ? 0 : 1024), best_ = false, paused_ = false;
        t_ = countdown_ = finish_ = penalty_ = split_[0] = split_[1] = 0;
        if (!no_room_) {
            load_ghost();
            car_ = Car();
            place(g_stage.start_s - 6);
            if (built) built();
        }
        phase_ = no_room_ ? P_NONE : P_READY;
        if (no_room_) publish();
    }
    if (phase_ == P_NONE || phase_ == P_LOADING) return;
    if (a.pause >= 0) paused_ = a.pause;
    if (a.go) {
        save_ghost();
        car_ = Car();   // a whole one: damage lasts for one run
        place(g_stage.start_s - 6);
        t_ = finish_ = penalty_ = split_[0] = split_[1] = 0, best_ = false, steer_ = gas_ = brake_ = 0;
        made_.clear(), countdown_ = 3.5f, phase_ = P_COUNTDOWN, runs_++;
        level_ = true;
    }
    if (a.back && phase_ == P_RACE) place(fmaxf(g_stage.start_s - 6, along_ - 4)), penalty_ += RESET_COSTS, resets_++;
    if (a.shift) in_.shift = a.shift;
    if (a.load >= 0 || a.go || a.back || a.pause >= 0) publish();
}

void Race::publish()
{
    Pose g;
    std::lock_guard<std::mutex> lk(mx_);
    if (ask_.load >= 0 || ask_.go) return;   // for everybody else that has already happened
    Now &n = now_;
    n.car = car_, n.phase = phase_, n.paused = paused_, n.best = best_, n.stage = stage_, n.no_room = no_room_;
    n.gas = g_trial.pilot ? robot_.throttle : in_.throttle, n.braking = (g_trial.pilot ? robot_.brake : in_.brake) > 0.05f, n.t = t_, n.countdown = countdown_, n.along = along_, n.across = across_, n.split[0] = split_[0], n.split[1] = split_[1];
    n.finish = finish_, n.penalty = penalty_, n.resets = resets_, n.runs = runs_, n.at = port::micros();
    n.ghost = set_.ghost && phase_ == P_RACE && pose(t_, &g);
    if (n.ghost) n.ghost_at = g;
}

void Race::advance(float dt)
{
    if (phase_ == P_NONE || phase_ == P_LOADING) return;
    if (!paused_) {
        const Setup s = setup();
        const Hands h = look ? look() : Hands();
        controls(s, h, dt);
        for (left_ += dt; left_ >= DT; left_ -= DT) step(s);
        if (phase_ == P_FINISHED && fabsf(car_.speed) < 0.3f) save_ghost();
    }
    publish();
}

int Race::run()
{
    uint64_t was = port::micros();
    uint32_t looked = os::millis();
    while (!quit) {
        work();
        const uint64_t t = port::micros();
        advance(fminf((float)(t - was) * 1e-6f, 0.06f) * g_trial.hurry);   // when there's no time for all of it the race slows down instead of jumping
        was = t;
        if (os::millis() - looked > 100) { looked = os::millis(); if (os::check()) break; }
        port::yield_ms(paused_ || phase_ == P_NONE ? 20 : phase_ == P_READY ? 8 : 4);
    }
    save_ghost();
    return 0;
}

}  // namespace rally
