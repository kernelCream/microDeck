// TinyDeck Keeper: the game. The clock, the weather, the lamp room, the ships, the supply boat, the
// log and the keeper's standing. Everything here runs on the Cardputer; the CYD only draws the view.
#pragma once
#include <stdint.h>
#include "keeper.h"

namespace game {

enum Sky { SKY_CLEAR, SKY_FAIR, SKY_CLOUDY, SKY_FOG, SKY_RAIN, SKY_STORM, SKY_N };   // as KW_*
enum Fc { FC_BETTER, FC_SAME, FC_WORSE, FC_N };
enum Speed { SP_SLOW, SP_GENTLE, SP_BRISK, SP_QUICK, SP_N };
enum Item { IT_OIL, IT_POLISH, IT_SPRING, IT_BAROGRAPH, IT_TELESCOPE, IT_CAT, IT_PAINT, IT_N };

struct Reading {
    uint8_t done;            // written in the log
    uint8_t sky_true, sky_said, fc_said;
    int8_t fc_ok;            // -1 not yet known, 0 wrong, 1 right
    uint8_t pad;
    float baro, wind_kt, wind_dir, badness;
};

struct Ship {
    uint8_t active, kind, name, phase;   // phase: the tender's 0 in, 1 alongside, 2 out
    float x, z, hdg, speed;              // m, degrees, m per game minute
    float left;                          // metres to the end of its course
    float need, ok;                      // game minutes it needed the light, and had it
    float wait;                          // the tender: minutes alongside
    uint8_t hailed, seen, pad[2];
};

struct World {
    uint32_t magic;
    double minutes;          // game minutes since day 1, 00:00
    // the lamp room
    uint8_t lamp, horn, rest, paused;
    float oil;               // hours of burning in the lamp
    float stock;             // hours of oil in the store
    float soot;              // 0 clean .. 1 black
    float weight;            // the clockwork weight, 1 wound .. 0 run down
    float lens_deg;
    // the weather
    float P, P3h[6];         // barometer (hPa), and its readings over the last hours
    float phase, rate, amp;  // the passing systems
    float cloud, fog, rain, wind, wdir, swell;
    float fog_target, fog_until;
    float gust;
    // the keeper
    float rep;               // standing 0..100
    int32_t coins, owed;
    uint16_t helped, failed, nights, readings_ok;
    uint8_t owned[IT_N];     // what the keeper has
    uint8_t ordered[IT_N];   // on order for the next supply boat
    uint8_t letters, letter_new;
    // tonight
    float lit_at, out_at, dark_min;   // when lit / put out (hours), minutes dark when it should have shone
    uint8_t night_open, warned_dusk, warned_dawn, warned_weight, warned_oil, warned_fog;
    uint8_t t_read, t_sky_ok, t_fc_ok, t_ships_ok, t_ships_bad, t_pad[3];   // tonight's tally
    Reading log[6];          // 00 04 08 12 16 20
    int16_t log_day;
    float barograph[48];     // the last 24 hours, every half hour
    uint8_t baro_i, pad0[3];
    Ship ships[KP_MAXSHIPS];
    float next_ship;
    // the view and the settings
    uint8_t view, speed, volume, bright;
    float yaw[KV_COUNT], pitch[KV_COUNT];
    uint32_t rng;
    char journal[8][44];
    uint8_t journal_n, pad1[3];
};
extern World W;

// time
int day();                 // 1..
float hour();              // 0..24
const char *clock_str();   // "21:47"
float game_rate();         // game minutes per real second, now
bool is_dark();            // the light should be burning
// weather
int sky_now();             // SKY_*
int beaufort(float kt);
float trend3h();           // hPa over 3 hours
const char *sky_name(int s);
const char *wind_name(float deg);
// duties
int reading_due();         // the log slot open now (0..5), -1 none
int next_reading_hour();
bool lens_turning();
bool light_ok();           // lit, oil, turning, clean enough
// actions (return a line for the keeper, or nullptr)
const char *toggle_lamp();
const char *wind_clock();  // one turn of the crank
const char *fill_lamp();
const char *clean_lens();
const char *toggle_horn();
const char *write_reading(int slot, int sky, int fc);
const char *hail();
void set_rest(bool on);
// the shop
int price(int item);
const char *item_name(int item);
const char *item_note(int item);
const char *order(int item);
// the letters
const char *letter(int n);

void init();               // load or start fresh
void new_game();
void save();
void tick(float real_dt);  // run the world on
void fill_view(kp_state_t *s);
void journal(const char *fmt, ...);
// things that happened, for the CYD banner and the sound (polled)
struct Event { uint8_t kind; uint8_t secs; char text[76]; };
enum { EV_INFO, EV_GOOD, EV_WARN };
bool next_event(Event *e);
enum Cue { CUE_NONE, CUE_LAMP_ON, CUE_LAMP_OFF, CUE_WIND, CUE_HORN, CUE_SHIP_HORN, CUE_BELL, CUE_PENCIL, CUE_THUNDER, CUE_POUR, CUE_CLOTH, CUE_CHIME };
bool next_cue(int *c);
void cue(int c);

}  // namespace game
