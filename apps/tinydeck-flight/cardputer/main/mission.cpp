// What you are doing: free flight, the landing challenge, or a flight-school lesson.
// Lessons are short steps checked live against the flight model; instructions appear on both
// screens (a banner on the CYD, the coach line on the Cardputer).
#include "mission.h"
#include "sim.h"
#include "wire.h"
#include "hw.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

namespace mission {
namespace {

int s_mode = M_FREE, s_lesson = 0, s_step = 0;
char s_coach[96];
uint32_t s_t0, s_hold_t;
bool s_scored;
float s_score;
float s_td_seen_time = -1;
int s_crash_seen;

void say(const char *coach, const char *banner, int kind = 0, int secs = 6)
{
    snprintf(s_coach, sizeof s_coach, "%s", coach);
    wire::msg(kind, secs, banner ? banner : coach);
}

// ---- grading a landing like the sims do: how softly, how straight, where, how slow
void grade(const Touchdown &td)
{
    float fpm = fabsf(td.fpm);
    float soft = fpm < 120 ? 40 : fpm < 240 ? 32 : fpm < 400 ? 22 : fpm < 600 ? 10 : 0;
    float center = td.on_runway ? fmaxf(0, 25 - fabsf(td.offset_m) * 3) : 0;
    float zone = !td.on_runway ? 0 : (td.along_m >= 150 && td.along_m <= 450) ? 25 : (td.along_m < 150 ? 10 : fmaxf(0, 25 - (td.along_m - 450) / 20));
    float speed = td.ias_kt < 58 ? 10 : td.ias_kt < 65 ? 6 : 2;
    float score = soft + center + zone + speed - td.bounces * 10;
    if (score < 0) score = 0;
    s_score = score;
    const char *word = fpm < 120 ? "BUTTER!" : fpm < 240 ? "Smooth" : fpm < 400 ? "Firm" : "Hard";
    const char *grade_s = score >= 90 ? "A+" : score >= 80 ? "A" : score >= 65 ? "B" : score >= 50 ? "C" : score >= 35 ? "D" : "F";
    char b[96];
    snprintf(b, sizeof b, "%s %.0f fpm  %s  score %.0f", word, fpm, grade_s, score);
    char c[96];
    snprintf(c, sizeof c, "%s %.0f fpm, %.0f kt, %.0f m in, %.1f m off\nGrade %s (%.0f). Enter: try again", word, fpm, td.ias_kt, td.along_m,
             fabsf(td.offset_m), grade_s, score);
    snprintf(s_coach, sizeof s_coach, "%s", c);
    wire::msg(score >= 65 ? 1 : 2, 12, b);
    if (s_mode == M_CHALLENGE && score > sim::S.best_landing) {
        sim::S.best_landing = score;
        sim::save_settings();
        wire::msg(1, 12, "New best landing!");
    }
}

// ---- lessons
struct Lesson { const char *title; int start; };
const Lesson LESSONS[M_LESSONS] = {
    {"First Takeoff", sim::START_KTDK27}, {"Level Off & Turn", sim::START_AIR}, {"Slow Flight & Stall", sim::START_AIR},
    {"Landing", sim::START_FINAL27}, {"Cross-Country", sim::START_KTDK27},
};

void lesson_step()
{
    const Fdm &F = sim::F;
    const Controls &C = sim::C;
    uint32_t now = hw::millis();
    auto next = [&](const char *coach, const char *banner, int kind = 0) { s_step++; s_t0 = now; say(coach, banner, kind); };
    switch (s_lesson) {
        case 0:   // first takeoff
            if (s_step == 0) next("Throttle full: press 0.\nKeep straight with A/D (auto-rudder steers).", "Full power: press 0");
            else if (s_step == 1 && C.throttle > 0.95f) next("Accelerating... at 55 kt pull back\ngently: hold . (or S)", "At 55 kt, pull back gently");
            else if (s_step == 2 && !F.on_ground && F.agl_m > 3) next("You're flying! Hold about 75 kt.\nClimb to 1000 ft.", "Climb to 1000 ft at 75 kt", 1);
            else if (s_step == 3 && F.alt_ft > 1000) next("1000 ft. Push gently to level off,\nthrottle 7 for cruise. Well done!", "Level off: lesson complete!", 1);
            break;
        case 1:   // level off and turn
            if (s_step == 0) next("Hold 2500 ft. Use the trim [ ] so\nyou don't have to hold the yoke.", "Hold 2500 ft for 10 seconds");
            else if (s_step == 1) {
                if (fabsf(F.alt_ft - 2500) > 120) s_hold_t = now;
                if (now - s_hold_t > 10000) next("Now bank LEFT (A) about 20 degrees\nand turn to heading 180.", "Turn left to heading 180");
            } else if (s_step == 2 && fabsf(F.hdg - 180) < 12) next("Roll out: level the wings (D).", "Level the wings");
            else if (s_step == 3 && fabsf(F.roll) < 5) next("Turn complete. Nicely flown!", "Lesson complete!", 1);
            break;
        case 2:   // slow flight and stall
            if (s_step == 0) next("Throttle to idle: press 1.\nHold the altitude as you slow down.", "Idle (1), hold altitude");
            else if (s_step == 1 && F.stall_warn > 0.2f) next("Hear the horn? Keep raising the nose\nslowly until it stalls...", "Keep pulling until it stalls");
            else if (s_step == 2 && F.alpha > 0.25f) next("STALL! Recover: push forward (E)\nand full power (0).", "RECOVER: nose down, full power", 2);
            else if (s_step == 3 && F.ias_kt > 70 && F.vs_fpm > -200 && C.throttle > 0.9f) next("Recovered. That's how pilots\npractise stalls. Great job!", "Lesson complete!", 1);
            break;
        case 3:   // landing
            if (s_step == 0) next("Flaps full: press F twice.\nHold 65 kt, follow the PAPI lights.", "Flaps 30 (F F), 65 kt");
            else if (s_step == 1 && C.flaps >= 3) next("PAPI: 2 white + 2 red = on the path.\nAll red = too low, all white = high.", "2 white 2 red: on the glide path");
            else if (s_step == 2 && F.agl_m < 15) next("Over the runway: throttle idle (1),\ngently raise the nose to flare.", "Idle and flare!");
            break;
        case 4:   // cross-country
            if (s_step == 0) next("Take off and fly to Lakeside Field\n(KLKF), 6 nm north-east. Map: Tab.", "Fly to KLKF and land there");
            break;
    }
}

}  // namespace

void begin(int mode, int lesson)
{
    s_mode = mode;
    s_lesson = lesson;
    s_step = 0;
    s_scored = false;
    s_coach[0] = 0;
    s_t0 = s_hold_t = hw::millis();
    s_td_seen_time = -1;
    switch (mode) {
        case M_CHALLENGE:
            sim::restart(sim::START_FINAL27);
            say("Landing challenge: land on 27.\nSoft, on the centerline, in the zone.", "LANDING CHALLENGE: land on runway 27", 0, 8);
            break;
        case M_LESSON:
            sim::restart(LESSONS[lesson].start);
            say(LESSONS[lesson].title, LESSONS[lesson].title, 0, 4);
            break;
        default:   // free flight: `lesson` is where to start (sim::Start)
            sim::restart(lesson >= 0 && lesson < sim::START_COUNT ? lesson : sim::START_KTDK27);
            s_coach[0] = 0;
            break;
    }
}

void restart_same() { begin(s_mode, s_lesson); }

void tick()
{
    const Fdm &F = sim::F;
    if (F.crashed && !s_crash_seen) {
        s_crash_seen = 1;
        char b[64];
        snprintf(b, sizeof b, "CRASH: %s", F.crash_reason);
        say("Crashed. Enter to try again.", b, 2, 30);
    }
    if (!F.crashed) s_crash_seen = 0;
    if (s_mode == M_LESSON && !F.crashed) lesson_step();
    // a landing to grade: challenge, the landing lesson, the cross-country, and free flight
    if (F.last_td.valid && F.time != s_td_seen_time && F.on_ground && !s_scored) {
        if (F.ias_kt < 25 || (F.last_td.valid && F.time > 0 && !F.crashed && F.ias_kt < 40)) {
            s_scored = true;
            s_td_seen_time = F.time;
            if (s_mode == M_LESSON && s_lesson == 4 && F.last_td.runway != 1) say("That's not Lakeside... take off\nagain and head north-east.", "Wrong airport!", 2);
            else grade(F.last_td);
        }
    }
    if (!F.on_ground) s_scored = false;
}

const char *coach() { return s_coach; }
int mode() { return s_mode; }
const char *lesson_title(int i) { return i >= 0 && i < M_LESSONS ? LESSONS[i].title : ""; }

}  // namespace mission
