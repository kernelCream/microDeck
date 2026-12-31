// Rally's race: the car's physics 500 times a second on a thread of its own, the clock, splits, resets and penalties, the
// ghost of your best run. The window looks at it through now(), and asks for things with the functions below it.
#pragma once
#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>
#include "car.h"
#include "stage.h"

namespace rally {

enum Phase : uint8_t { P_NONE, P_LOADING, P_READY, P_COUNTDOWN, P_RACE, P_FINISHED };
enum Help : uint8_t { HELP_FULL, HELP_SOME, HELP_NONE };   // brakes, traction and slides / brakes / you're on your own
enum Medal : uint8_t { MD_NONE, MD_BRONZE, MD_SILVER, MD_GOLD, MD_PLATINUM };
constexpr int STAGE_MAX = 8;
constexpr float RESET_COSTS = 5;     // seconds

struct Setup { uint8_t help = HELP_FULL; bool manual = false, ghost = true, sound = true; uint8_t tilt = 0; };   // tilt: 0 off, 1 on, 2 the other way
struct Record { float t = 0, split[2] = {0, 0}; };           // 0: none yet
struct Hands { float steer = 0; bool gas = false, brake = false, hand = false; };   // what the fingers and keys want: steer -1, 0, 1

struct GhostStep { int16_t x, z, y; uint16_t hdg; int8_t pitch, roll; };   // 6 a second: 1/8 m, 1/16 m, 1/65536 turn, degrees
struct Pose { float x, y, z, hdg, pitch, roll; };

// Everything there is to see and hear at one moment.
struct Now {
    Car car;
    Phase phase = P_NONE;
    bool paused = false, ghost = false, braking = false, best = false, no_room = false;   // best: a record, just now; no_room: no memory for the stage
    int stage = -1;
    float gas = 0, t = 0, countdown = 0, along = 0, across = 0, split[2] = {0, 0}, finish = 0, penalty = 0;
    Pose ghost_at = {};
    uint64_t at = 0;                 // when (microseconds)
    uint32_t resets = 0, runs = 0;   // how many so far: something happened when they change
};

struct Race {
    // from any thread
    Now now();
    void load(int stage);            // builds it and puts the car on the line; P_READY when it's done
    void go();                       // the countdown, from the start line
    void pause(bool on);
    void back_on_road();             // at a price
    void shift(int d);
    void setup(const Setup &s);
    Setup setup();
    void tilt(float ax, float az);   // the motion sensor, as it comes
    void level();                    // how it's held now is straight on
    void record(int stage, const Record &r);
    Record record(int stage);
    std::string ghost_file(int stage) const;
    std::string dir;                 // where the ghosts are kept; "" for nowhere
    std::atomic<bool> quit{false};
    std::function<Hands()> look;     // on its thread: what the keys and fingers want now
    std::function<void()> built;     // on its thread, when a stage is ready and nobody has seen it yet

    int run();                       // the thread; tests call advance() themselves
    void advance(float dt);          // so much time goes by
    void work();                     // what was asked for

private:
    std::mutex mx_;                  // the picture of now, and what's asked
    Now now_;
    Record rec_[STAGE_MAX];
    Setup set_;
    struct { int load = -1; bool go = false, back = false; int pause = -1, shift = 0; } ask_;
    std::atomic<float> ax_{0}, az_{1};
    std::atomic<bool> level_{true}, tilted_{false};

    // the racing thread's own
    Car car_;
    Input in_, robot_;
    Phase phase_ = P_NONE;
    bool paused_ = false, best_ = false, no_room_ = false, unsaved_ = false;
    int stage_ = -1, ticks_ = 0;
    float steer_ = 0, gas_ = 0, brake_ = 0, tilt_ = 0, level_at_ = 0, left_ = 0;
    float t_ = 0, countdown_ = 0, along_ = 0, across_ = 0, split_[2] = {0, 0}, finish_ = 0, penalty_ = 0, lost_ = 0, rec_next_ = 0;
    uint32_t resets_ = 0, runs_ = 0;
    std::vector<GhostStep> made_, played_;
    void place(float s);
    void step(const Setup &s);
    void controls(const Setup &s, const Hands &h, float dt);
    void publish();
    bool pose(float t, Pose *p) const;
    void load_ghost();
    void save_ghost();
};

// For the tests: somebody else at the wheel, and time that flies.
struct Trial { void (*pilot)(const Car &c, Input &in, float along, float dt) = nullptr; float hurry = 1; };
extern Trial g_trial;

Medal medal_for(int stage, float t);
const char *medal_name(Medal m);
uint32_t medal_colour(Medal m);              // 24 bits
std::string clock_text(float t, int digits = 1);   // 2:31.4
int next_notes(float along, const PaceNote **out, float *dist, int n);   // the co-driver's, from here on

// The engine, turbo, tyres and knocks: 16-bit samples at SOUND_HZ, made from the car as it is.
constexpr int SOUND_HZ = 16000;
struct Synth;
Synth *synth_new();
void synth_free(Synth *s);
void synth_beep(Synth *s, float hz, float secs, float vol = 0.6f);
void synth_block(Synth *s, const Now &n, bool quiet, int16_t *out, int count);

}  // namespace rally
