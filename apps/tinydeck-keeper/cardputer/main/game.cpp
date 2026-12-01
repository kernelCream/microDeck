#include "game.h"
#include "hw.h"
#include "nvs.h"
#include "esp_random.h"
#include "esp_log.h"
#include <math.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <ctype.h>

namespace game {

World W;
static const uint32_t MAGIC = 0x4B505233;   // bump when World changes
static const float RATE[SP_N] = {0.25f, 0.5f, 1.0f, 3.0f};   // game minutes per real second
static const float LENS_DPS = 30;          // the lens turns 30 degrees a (real) second: a flash every 6 s
static const float OIL_CAP = 14;           // hours: the lamp holds a night's oil
static const float SHIP_ZONE = 5000;       // ships this near need the light


// ---------------------------------------------------------------- small helpers
static float frand()
{
    uint32_t x = W.rng ? W.rng : 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    W.rng = x;
    return (x >> 8) / 16777216.0f;
}
static float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static float hashf(int i)
{
    uint32_t h = (uint32_t)i * 2654435761u;
    h ^= h >> 15; h *= 2246822519u; h ^= h >> 13;
    return (h & 0xFFFF) / 65535.0f;
}
static float vnoise(float t)   // smooth 0..1
{
    int i = (int)floorf(t);
    float f = t - i;
    f = f * f * (3 - 2 * f);
    return hashf(i) + (hashf(i + 1) - hashf(i)) * f;
}
static float angdiff(float a, float b) { float d = fmodf(a - b + 540, 360) - 180; return d; }

// ---------------------------------------------------------------- events and cues
static Event s_ev[8];
static int s_ev_r, s_ev_w;
static void event(int kind, int secs, const char *fmt, ...)
{
    Event &e = s_ev[s_ev_w & 7];
    e.kind = (uint8_t)kind;
    e.secs = (uint8_t)secs;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e.text, sizeof e.text, fmt, ap);
    va_end(ap);
    s_ev_w++;
    if (s_ev_w - s_ev_r > 8) s_ev_r = s_ev_w - 8;
}
bool next_event(Event *e)
{
    if (s_ev_r == s_ev_w) return false;
    *e = s_ev[s_ev_r & 7];
    s_ev_r++;
    return true;
}
static volatile uint8_t s_cue[16];
static volatile int s_cue_r, s_cue_w;
void cue(int c) { s_cue[s_cue_w & 15] = (uint8_t)c; s_cue_w = s_cue_w + 1; }
bool next_cue(int *c)
{
    if (s_cue_r == s_cue_w) return false;
    *c = s_cue[s_cue_r & 15];
    s_cue_r = s_cue_r + 1;
    return true;
}
void journal(const char *fmt, ...)
{
    for (int i = 7; i > 0; i--) memcpy(W.journal[i], W.journal[i - 1], sizeof W.journal[0]);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(W.journal[0], sizeof W.journal[0], fmt, ap);
    va_end(ap);
    if (W.journal_n < 8) W.journal_n++;
}

// ---------------------------------------------------------------- time
int day() { return (int)(W.minutes / 1440) + 1; }
float hour() { return (float)fmod(W.minutes, 1440.0) / 60.0f; }
const char *clock_str()
{
    static char b[8];
    int m = (int)fmod(W.minutes, 1440.0);
    snprintf(b, sizeof b, "%02d:%02d", m / 60, m % 60);
    return b;
}
float game_rate()
{
    if (W.paused) return 0;
    return RATE[W.speed % SP_N] * (W.rest ? 30 : 1);
}
bool is_dark() { float h = hour(); return h >= 18.25f || h < 5.75f; }

// ---------------------------------------------------------------- weather
float trend3h()
{
    int j = (W.baro_i + 48 - 6) % 48;
    return W.P - W.barograph[j];
}
int sky_now()
{
    if (W.wind > 33 && W.rain > 0.3f) return SKY_STORM;
    if (W.rain > 0.25f) return SKY_RAIN;
    if (W.fog > 0.35f) return SKY_FOG;
    if (W.cloud > 0.62f) return SKY_CLOUDY;
    if (W.cloud > 0.25f) return SKY_FAIR;
    return SKY_CLEAR;
}
const char *sky_name(int s)
{
    static const char *const N[SKY_N] = {"Clear", "Fair", "Cloudy", "Fog", "Rain", "Storm"};
    return N[s % SKY_N];
}
int beaufort(float kt)
{
    static const float B[12] = {1, 3, 6, 10, 16, 21, 27, 33, 40, 47, 55, 63};
    int f = 0;
    while (f < 12 && kt >= B[f]) f++;
    return f;
}
const char *wind_name(float deg)
{
    static const char *const N[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    int i = (int)floorf(fmodf(deg + 360 + 22.5f, 360) / 45) & 7;
    return N[i];
}
static float badness() { return W.cloud * 0.3f + W.rain * 0.8f + W.fog * 0.6f + clampf((W.wind - 10) / 30, 0, 1) * 0.8f; }

static void weather(float dtm)
{
    float d = dtm / 1440;
    W.phase += W.rate * d;
    if (W.phase >= 1) {   // the next system: how deep its low will be
        W.phase -= 1;
        W.rate = 0.28f + frand() * 0.4f;
        W.amp = 5 + frand() * frand() * 30;
    }
    float t = (float)(W.minutes / 1440.0);
    float Pt = 1013 + W.amp * cosf(W.phase * 6.2831853f) + 2.5f * (vnoise(t * 3) - 0.5f);
    W.P += (Pt - W.P) * clampf(dtm / 90, 0, 1);
    float tr = trend3h();
    float low = fmaxf(0, 1016 - W.P);
    float wt = (4 + low * 1.15f + fabsf(tr) * 2.2f) * (0.8f + 0.4f * vnoise(t * 30 + 7));
    W.wind += (wt - W.wind) * clampf(dtm / 40, 0, 1);
    float dir_t = (tr < 0 ? 205 : 295) + 40 * (vnoise(t * 4 + 3) - 0.5f);   // backing southerly ahead of a low, north-westerly behind
    W.wdir = fmodf(W.wdir + angdiff(dir_t, W.wdir) * clampf(dtm / 150, 0, 1) + 360, 360);
    float ct = clampf((1021 - W.P) / 19 + (tr < -1 ? 0.2f : 0) + 0.35f * (vnoise(t * 9 + 11) - 0.45f), 0.02f, 1);
    W.cloud += (ct - W.cloud) * clampf(dtm / 60, 0, 1);
    float rt = (W.P < 1006 && W.cloud > 0.65f) ? clampf((1008 - W.P) / 14, 0, 1) * (vnoise(t * 14 + 5) > 0.42f ? 1 : 0.15f) : 0;
    W.rain += (rt - W.rain) * clampf(dtm / 25, 0, 1);
    if (W.wind > 14 || W.minutes > W.fog_until) W.fog_target = 0;
    W.fog += (W.fog_target - W.fog) * clampf(dtm / 50, 0, 1);
    float sw = clampf(W.wind / 38, 0.08f, 1);
    W.swell += (sw - W.swell) * clampf(dtm / 150, 0, 1);
}
static void maybe_fog(int h)   // on the hour: still, settled nights breed fog toward dawn
{
    if (W.fog_target > 0) return;
    float p = 0;
    if (h >= 1 && h <= 5 && W.wind < 12 && W.P > 1005) p = 0.22f;
    else if (h >= 12 && h <= 18 && W.wind < 10) p = 0.05f;
    if (frand() < p) {
        W.fog_target = 0.45f + frand() * 0.5f;
        W.fog_until = (float)W.minutes + 200 + frand() * 300;
    }
}

// ---------------------------------------------------------------- the lamp room
bool lens_turning() { return W.lamp && W.weight > 0; }
bool light_ok() { return W.lamp && W.weight > 0 && W.soot < 0.75f; }

const char *toggle_lamp()
{
    static char b[76];
    if (W.lamp) {
        W.lamp = 0;
        W.out_at = hour();
        cue(CUE_LAMP_OFF);
        return "You turn down the wick. The lamp is out.";
    }
    if (W.oil < 0.1f) return "The lamp is dry: fill it first (O).";
    W.lamp = 1;
    if (W.lit_at < 0) W.lit_at = hour();
    cue(CUE_LAMP_ON);
    float h = hour();
    if (h > 7 && h < 16.5f) return "The lamp burns in broad daylight. Oil to waste!";
    snprintf(b, sizeof b, "The wick catches; the lantern glows. Lit at %s.", clock_str());
    return b;
}
const char *wind_clock()
{
    static char b[76];
    if (W.weight >= 0.999f) return "The weights are right up. Fully wound.";
    W.weight = fminf(1, W.weight + 0.07f);
    cue(CUE_WIND);
    if (W.weight >= 0.999f) {
        float hrs = W.owned[IT_SPRING] ? 6 : 3.2f;
        snprintf(b, sizeof b, "Wound. The weights will run for %.0f hours.", hrs);
        W.warned_weight = 0;
        return b;
    }
    return nullptr;
}
const char *fill_lamp()
{
    static char b[76];
    if (W.lamp) return "Put the lamp out before you pour oil.";
    if (W.oil >= OIL_CAP - 0.05f) return "The lamp is full.";
    if (W.stock <= 0.05f) {
        int d = day(), next = (d / 4 + 1) * 4;
        snprintf(b, sizeof b, "The store is out of oil! The boat comes on day %d.", next);
        return b;
    }
    float n = fminf(OIL_CAP - W.oil, W.stock);
    W.oil += n;
    W.stock -= n;
    W.warned_oil = 0;
    cue(CUE_POUR);
    snprintf(b, sizeof b, "You fill the lamp: %.0f hours of oil. %.0f h left in store.", W.oil, W.stock);
    return b;
}
const char *clean_lens()
{
    if (W.lamp) return "The lens is too hot. Clean it by day, lamp out.";
    if (W.soot < 0.05f) return "The prisms are spotless already.";
    W.soot = 0;
    cue(CUE_CLOTH);
    return "You polish the prisms until they gleam.";
}
const char *toggle_horn()
{
    W.horn ^= 1;
    if (W.horn) { cue(CUE_HORN); W.warned_fog = 1; return "The fog signal is sounding."; }
    return "The fog signal is silent.";
}

// ---------------------------------------------------------------- the log
int reading_due()
{
    float h = hour();
    for (int s = 0; s < 6; s++) {
        float c = s * 4.0f;
        float d = h - c;
        if (d >= 0 && d < 1.0f) return W.log[s].done ? -1 : s;   // the hour after the bell
    }
    return -1;
}
int next_reading_hour()
{
    float h = hour();
    int due = reading_due();
    if (due >= 0) return due * 4;
    for (int c = 4; c <= 24; c += 4) if (c > h) return c % 24;
    return 0;
}
const char *write_reading(int slot, int sky, int fc)
{
    static char b[76];
    if (slot < 0 || slot > 5) return nullptr;
    Reading &r = W.log[slot];
    r.done = 1;
    r.sky_true = (uint8_t)sky_now();
    r.sky_said = (uint8_t)sky;
    r.fc_said = (uint8_t)fc;
    r.fc_ok = -1;
    r.baro = W.P;
    r.wind_kt = W.wind;
    r.wind_dir = W.wdir;
    r.badness = badness();
    W.t_read++;
    cue(CUE_PENCIL);
    if (sky == r.sky_true) {
        W.t_sky_ok++;
        W.rep = fminf(100, W.rep + 0.15f);
        W.readings_ok++;
        snprintf(b, sizeof b, "Logged %02d:00. %s, %s %d, %.0f hPa. A true reading.", slot * 4, sky_name(sky), wind_name(W.wdir), beaufort(W.wind), W.P);
    } else
        snprintf(b, sizeof b, "Logged %02d:00. (The sky looked more %s.)", slot * 4, sky_name(r.sky_true));
    return b;
}
static void check_forecast(int slot)
{
    Reading &r = W.log[slot];
    if (!r.done || r.fc_ok >= 0) return;
    float d = badness() - r.badness;
    int real = d > 0.12f ? FC_WORSE : d < -0.12f ? FC_BETTER : FC_SAME;
    r.fc_ok = real == r.fc_said;
    if (r.fc_ok) {
        W.t_fc_ok++;
        W.rep = fminf(100, W.rep + 0.25f);
        static const char *const N[3] = {"better", "no change", "worse"};
        event(EV_GOOD, 3, "Your %02d:00 forecast was right: %s.", slot * 4, N[real]);
    }
}

// ---------------------------------------------------------------- ships
static const char *const NAMES[] = {"Marigold", "Wren", "Corrie", "Ellen May", "Kittiwake", "Brightwater", "Hesper", "Tern",
                                    "Saltire", "Morven", "Lark", "Good Intent", "Fulmar", "Islay Rose", "Petrel", "Dawn Treader",
                                    "Calliope", "Heron", "Seaholly", "Merlin", "Bonny Jean", "Gannet", "Starling", "Northern Belle"};
static const int NNAMES = sizeof NAMES / sizeof NAMES[0];
static const char *const KINDN[KS_COUNT] = {"steamer", "schooner", "fishing boat", "supply boat"};
struct Route { float ax, az, bx, bz; uint8_t kinds; };
static const Route ROUTES[] = {
    {-1300, 7600, -1450, -7600, 3},    // the western lane
    {-1900, -7600, -1700, 7600, 3},
    {-7600, -2700, 5400, 300, 7},      // the harbour run, south of the island
    {5400, 900, -5000, 3800, 6},       // out to the fishing grounds, north
};
static const float SPEED[KS_COUNT] = {80, 55, 45, 70};   // m per game minute (unhurried, so they linger in view)

static void spawn_ship()
{
    int n = 0;
    for (auto &s : W.ships) n += s.active && s.kind != KS_TENDER;
    if (n >= 2) return;
    Ship *sp = nullptr;
    for (auto &s : W.ships) if (!s.active) { sp = &s; break; }
    if (!sp) return;
    const Route &r = ROUTES[(int)(frand() * 4) & 3];
    int kind;
    do kind = (int)(frand() * 3); while (!((r.kinds >> kind) & 1));
    float ax = r.ax, az = r.az, bx = r.bx, bz = r.bz;
    if (frand() < 0.5f) { float t = ax; ax = bx; bx = t; t = az; az = bz; bz = t; }
    float jx = (frand() - 0.5f) * 500, jz = (frand() - 0.5f) * 500;
    memset(sp, 0, sizeof *sp);
    sp->active = 1;
    sp->kind = (uint8_t)kind;
    sp->name = (uint8_t)(frand() * NNAMES);
    sp->x = ax + jx; sp->z = az + jz;
    float dx = bx - ax, dz = bz - az;
    sp->hdg = atan2f(dx, dz) * 57.29578f;
    sp->speed = SPEED[kind] * (0.85f + frand() * 0.3f);
    sp->left = sqrtf(dx * dx + dz * dz);
}
static void spawn_tender()
{
    for (auto &s : W.ships) if (s.active && s.kind == KS_TENDER) return;
    Ship *sp = nullptr;
    for (auto &s : W.ships) if (!s.active) { sp = &s; break; }
    if (!sp) sp = &W.ships[KP_MAXSHIPS - 1];   // (two ships at most besides: there is always room)
    memset(sp, 0, sizeof *sp);
    sp->active = 1;
    sp->kind = KS_TENDER;
    sp->name = 255;
    sp->x = 5200; sp->z = 12;
    sp->hdg = 270;
    sp->speed = SPEED[KS_TENDER];
    sp->left = 5200 - 196;
}
static void deliver()
{
    float oil = 48 + 24 * W.ordered[IT_OIL];
    W.stock += oil;
    int paid = W.owed;
    W.coins += W.owed;
    W.owed = 0;
    int got = 0;
    if (W.ordered[IT_PAINT]) W.rep = fminf(100, W.rep + 5);
    for (int i = 1; i < IT_N; i++) if (W.ordered[i]) { W.owned[i] = 1; W.ordered[i] = 0; got++; }
    W.ordered[IT_OIL] = 0;
    W.letters++;
    W.letter_new = 1;
    cue(CUE_SHIP_HORN);
    event(EV_GOOD, 7, got ? "The supply boat is in: oil, %d shillings, your order and a letter." : "The supply boat is in: oil, %d shillings and a letter.", paid);
    journal("Day %d. Supply boat: %.0f h of oil, %d s.", day(), oil, paid);
}
static const char *ship_desc(const Ship &s)
{
    static char b[40];
    if (s.kind == KS_TENDER) return "the supply boat";
    snprintf(b, sizeof b, "the %s %s", KINDN[s.kind], NAMES[s.name % NNAMES]);
    return b;
}
static void ships(float dtm)
{
    W.next_ship -= dtm;
    if (W.next_ship <= 0) { spawn_ship(); W.next_ship = 50 + frand() * 160; }
    bool fog = W.fog > 0.35f, dark = is_dark();
    for (auto &s : W.ships) {
        if (!s.active) continue;
        float d0 = hypotf(s.x - KP_LIGHT_X, s.z - KP_LIGHT_Z);
        if (s.kind == KS_TENDER && s.phase == 1) {   // alongside the jetty
            if (hour() >= 13 || hour() < 8) { s.phase = 2; s.hdg = 90; s.left = 5200 - 196; cue(CUE_SHIP_HORN); event(EV_INFO, 4, "The supply boat casts off for the mainland."); }
            continue;
        }
        float step = s.speed * dtm;
        float h = s.hdg * 0.0174533f;
        s.x += sinf(h) * step;
        s.z += cosf(h) * step;
        s.left -= step;
        float d1 = hypotf(s.x - KP_LIGHT_X, s.z - KP_LIGHT_Z);
        if (s.kind == KS_TENDER) {
            if (s.phase == 0 && s.left <= 0) { s.phase = 1; s.x = 196; s.z = 12; s.hdg = 270; deliver(); }
            else if (s.phase == 2 && s.left <= 0) s.active = 0;
            continue;
        }
        bool near = d1 < SHIP_ZONE;
        if (near && !s.seen && (dark || fog)) {
            s.seen = 1;
            const char *bearing = wind_name(atan2f(s.x - KP_LIGHT_X, s.z - KP_LIGHT_Z) * 57.29578f);
            if (W.owned[IT_TELESCOPE]) event(EV_INFO, 5, "Through the glass: %s, to the %s.", ship_desc(s), bearing);
            else event(EV_INFO, 5, "A ship's lights to the %s.", bearing);
            if (W.rest) { W.rest = 0; }
        }
        if (near && (dark || fog)) {
            s.need += dtm;
            bool ok = (!dark || light_ok()) && (!fog || W.horn);
            if (ok) s.ok += dtm;
            // the closest point: a thank-you when the light is doing its work
            if (d1 > d0 && !s.hailed && s.need > 5 && ok && d1 < 3500) { s.hailed = 2; cue(CUE_SHIP_HORN); }
        }
        if (s.left <= 0) {
            if (s.need > 10) {
                float f = s.ok / s.need;
                if (f >= 0.85f) {
                    W.helped++; W.t_ships_ok++;
                    W.rep = fminf(100, W.rep + 1.0f);
                    event(EV_GOOD, 5, "%c%s passed safely by your light.", toupper(ship_desc(s)[0]), ship_desc(s) + 1);
                } else if (f < 0.5f) {
                    W.failed++; W.t_ships_bad++;
                    W.rep = fmaxf(0, W.rep - 3);
                    event(EV_WARN, 6, "%c%s had to grope past in the dark.", toupper(ship_desc(s)[0]), ship_desc(s) + 1);
                }
            }
            s.active = 0;
        }
    }
}
const char *hail()
{
    static char b[76];
    if (!W.lamp || !is_dark()) return "Signal with the lamp after dark.";
    Ship *best = nullptr;
    float bd = 3500;
    for (auto &s : W.ships) {
        if (!s.active || s.kind == KS_TENDER) continue;
        float d = hypotf(s.x - KP_LIGHT_X, s.z - KP_LIGHT_Z);
        if (d < bd) { bd = d; best = &s; }
    }
    if (!best) return "No ship near enough to signal.";
    if (best->hailed == 1) return "You've exchanged signals already.";
    best->hailed = 1;
    W.rep = fminf(100, W.rep + 0.5f);
    cue(CUE_CHIME);
    snprintf(b, sizeof b, "You flash a greeting; %s answers with her lamp.", W.owned[IT_TELESCOPE] ? NAMES[best->name % NNAMES] : "the ship");
    return b;
}

// ---------------------------------------------------------------- the shop (ordered, delivered by the boat)
int price(int i) { static const int P[IT_N] = {8, 30, 60, 45, 50, 25, 40}; return P[i % IT_N]; }
const char *item_name(int i)
{
    static const char *const N[IT_N] = {"Extra oil", "Brass polish", "Spring clockwork", "Barograph", "Telescope", "A ship's cat", "Fresh paint"};
    return N[i % IT_N];
}
const char *item_note(int i)
{
    static const char *const N[IT_N] = {"+24 h of oil on the next boat", "the lens soots up slower", "the weights run 6 hours",
                                        "draws the last day's pressure", "names the ships; hail them (H)", "company at the desk",
                                        "the tower gleams: +5 standing"};
    return N[i % IT_N];
}
const char *order(int i)
{
    static char b[76];
    if (i != IT_OIL && (W.owned[i] || W.ordered[i])) return W.owned[i] ? "You have that already." : "It's on order.";
    if (W.coins < price(i)) { snprintf(b, sizeof b, "Not enough money: %d of %d shillings.", (int)W.coins, price(i)); return b; }
    W.coins -= price(i);
    W.ordered[i]++;
    snprintf(b, sizeof b, "Ordered: %s. It comes on the next boat.", item_name(i));
    return b;
}

// ---------------------------------------------------------------- the letters
const char *letter(int n)
{
    static const char *const L[] = {
        "Dear Keeper,\nWelcome to the Skerry light. Old Tam\nsays the lamp likes a full belly and a\nclean face. Wind her well. The boat\ncomes every fourth day.\n  - The Board of Lights",
        "Keeper,\nThe Marigold's master asks me to thank\nwhoever kept the light so steady on\nthat dirty night. He swears he saw it\nthrough the rain from ten miles out.\n  - Harbourmaster Reid",
        "Dear Sir or Madam,\nMy boy is on the fishing boats now. I\nlook out at your light every night and\nfeel easier. Thank you for it.\n  - Mrs Agnes Lowrie, Kilbrae",
        "Keeper,\nA reminder that the weather returns\nare due at the quarter's end. Neat\nhands, honest barometers.\n  - The Met. Office (Coastal Div.)",
        "Hello from the mainland!\nWe watched the sunset from the pier\nand counted your flashes: every six\nseconds, just like the almanac says.\n  - The Kilbrae School, Class 2",
        "Keeper,\nThe new fishing grounds to the north\nare busy this season. Mind the small\nboats on foggy mornings.\n  - Harbourmaster Reid",
        "Dear Keeper,\nI kept your light forty years. Talk to\nher; she listens. And plant tatties by\nthe cottage wall, out of the wind.\n  - Tam McAllister",
        "Keeper,\nYour standing with the Board is noted.\nThe lens was ground in 1871 and there\nis none finer on this coast.\n  - The Board of Lights",
    };
    int k = sizeof L / sizeof L[0];
    return L[(n <= 0 ? 0 : n - 1) % k];
}

// ---------------------------------------------------------------- the night: begun at noon, summed up at nine
static void open_night()
{
    W.night_open = 1;
    W.lit_at = W.out_at = -1;
    W.dark_min = 0;
    W.warned_dusk = W.warned_dawn = W.warned_weight = W.warned_oil = 0;
    W.t_read = W.t_sky_ok = W.t_fc_ok = W.t_ships_ok = W.t_ships_bad = 0;
}
static void close_night()
{
    if (!W.night_open) return;
    float dr = 0;
    char lit[16] = "never lit", out[20] = "";
    if (W.lit_at >= 0) {
        int m = (int)(W.lit_at * 60);
        snprintf(lit, sizeof lit, "lit %02d:%02d", m / 60, m % 60);
        dr += (W.lit_at >= 17.4f && W.lit_at <= 18.5f) ? 1.5f : -1;
    }
    if (W.out_at >= 5.8f && W.out_at <= 7.5f) { dr += 0.5f; }
    if (W.lamp && hour() > 8) { dr -= 0.5f; snprintf(out, sizeof out, ", still burning"); }
    dr -= fminf(8, W.dark_min / 15);
    W.rep = clampf(W.rep + dr, 0, 100);
    int wage = 5 + (int)(W.rep / 20);
    W.owed += wage;
    W.nights++;
    journal("Night %d: %s%s. Ships %d safe. Log %d/6.", W.nights, lit, out, W.t_ships_ok, W.t_read);
    if (W.dark_min > 20) event(EV_WARN, 7, "Night %d: the light was dark %.0f minutes when it should have shone.", W.nights, W.dark_min);
    else event(EV_GOOD, 7, "Night %d kept. Ships safe: %d. Log %d/6. Wages +%d s.", W.nights, W.t_ships_ok, W.t_read, wage);
    W.night_open = 0;
}

// ---------------------------------------------------------------- the clock's hooks
static void on_half_hour(int hh)   // hh: half hours since midnight, 0..47
{
    W.barograph[W.baro_i] = W.P;
    W.baro_i = (W.baro_i + 1) % 48;
    if (hh & 1) return;
    int h = hh / 2;
    maybe_fog(h);
    if (h % 4 == 0) {   // a log slot opens
        int s = h / 4;
        check_forecast((s + 5) % 6);
        if (s == 0) { W.log_day = (int16_t)day(); for (auto &r : W.log) memset(&r, 0, sizeof r); }
        event(EV_INFO, 4, "%02d:00: a weather reading is due (K).", h);
        cue(CUE_BELL);
        if (W.rest) W.rest = 0;
    }
    if (h == 9) close_night();
    if (h == 12) open_night();
    if (h == 8 && day() % 4 == 0) spawn_tender();
    save();
}

static void stop_rest(const char *why)
{
    if (!W.rest) return;
    W.rest = 0;
    if (why) event(EV_INFO, 4, "%s", why);
}

static void duties(float dtm)
{
    float h = hour(), dth = dtm / 60;
    if (W.lamp) {
        W.oil -= dth;
        if (W.oil <= 0) {
            W.oil = 0; W.lamp = 0;
            cue(CUE_LAMP_OFF);
            event(EV_WARN, 6, "The lamp has burned dry and gone out!");
            stop_rest(nullptr);
        }
        W.soot = fminf(1, W.soot + dth * (W.owned[IT_POLISH] ? 0.042f : 0.065f));
        if (W.weight > 0) {
            W.weight -= dth / (W.owned[IT_SPRING] ? 6 : 3.2f);
            if (W.weight <= 0) {
                W.weight = 0;
                event(EV_WARN, 6, "The clockwork has run down: the lens has stopped!");
                stop_rest(nullptr);
            }
        }
        if (W.weight > 0 && W.weight < 0.15f && !W.warned_weight) { W.warned_weight = 1; event(EV_WARN, 5, "The weights are nearly down: wind the clockwork (W)."); stop_rest(nullptr); }
        if (W.oil < 1.5f && !W.warned_oil) { W.warned_oil = 1; event(EV_WARN, 5, "The lamp is low on oil."); stop_rest(nullptr); }
    }
    if (is_dark() && !light_ok()) W.dark_min += dtm;
    if (h >= 17.6f && h < 18.3f && !W.lamp && W.warned_dusk == 0) { W.warned_dusk = 1; event(EV_INFO, 5, "The sun is going down: lighting-up time is 18:00 (L)."); stop_rest(nullptr); }
    if (h >= 18.5f && !W.lamp && W.warned_dusk < 2) { W.warned_dusk = 2; event(EV_WARN, 5, "It's dark and the light isn't burning!"); stop_rest(nullptr); }
    if (h >= 6.0f && h < 9 && W.lamp && !W.warned_dawn) { W.warned_dawn = 1; event(EV_INFO, 5, "Sunrise. Time to put out the lamp (L)."); stop_rest(nullptr); }
    if (W.fog > 0.35f && !W.horn && !W.warned_fog) { W.warned_fog = 1; event(EV_WARN, 5, "Fog is rolling in: sound the fog signal (F)."); stop_rest(nullptr); }
    if (W.fog < 0.2f) {
        if (W.warned_fog && W.horn) event(EV_INFO, 4, "The fog is lifting.");
        W.warned_fog = 0;
    }
    // storms: thunder now and then
    if (sky_now() == SKY_STORM && frand() < dtm * 0.08f) cue(CUE_THUNDER);
}

// ---------------------------------------------------------------- the world, run on
void set_rest(bool on) { W.rest = on; }

void tick(float rdt)
{
    if (W.paused) return;
    if (lens_turning()) W.lens_deg = fmodf(W.lens_deg + LENS_DPS * rdt, 360);
    float dtm = game_rate() * rdt;
    // the clock, in steps so the hooks see every half hour
    bool was_resting = W.rest;
    while (dtm > 0) {
        float step = dtm > 1 ? 1 : dtm;
        int hh0 = (int)(fmod(W.minutes, 1440.0) / 30);
        W.minutes += step;
        int hh1 = (int)(fmod(W.minutes, 1440.0) / 30);
        weather(step);
        duties(step);
        ships(step);
        if (hh1 != hh0) on_half_hour(hh1);
        dtm -= step;
        if (was_resting && !W.rest) break;   // something wants the keeper: stop running fast
    }
}

void fill_view(kp_state_t *s)
{
    s->t_ms = hw::millis();
    s->hour = hour();
    s->hour_rate = game_rate() / 60;
    int v = W.view % KV_COUNT;
    s->view = (uint8_t)v;
    s->cam_yaw = W.yaw[v];
    s->cam_pitch = W.pitch[v];
    s->wind_dir = W.wdir;
    s->wind_kt = W.wind;
    s->cloud = W.cloud;
    s->fog = W.fog;
    s->rain = W.rain;
    s->swell = W.swell;
    s->lens_deg = W.lens_deg;
    s->lens_rate = lens_turning() && !W.paused ? LENS_DPS : 0;
    s->lamp = W.lamp;
    s->day = (uint8_t)day();
    s->flags = (W.paused ? KF_PAUSED : 0) | (W.rest ? KF_REST : 0) | (W.horn ? KF_HORN : 0);
    s->beam = (uint8_t)(255 * (1 - 0.75f * W.soot));
    s->nships = 0;
    float r = game_rate();
    bool lights = is_dark() || W.fog > 0.3f || hour() > 17.8f || hour() < 6.4f;
    for (auto &sh : W.ships) {
        if (!sh.active) continue;
        kp_ship_t &o = s->ships[s->nships++];
        o.x = sh.x; o.z = sh.z; o.hdg = sh.hdg;
        o.speed = (sh.kind == KS_TENDER && sh.phase == 1) ? 0 : sh.speed * r;
        o.kind = sh.kind;
        o.lights = lights;
    }
}

// ---------------------------------------------------------------- saving
void save()
{
    nvs_handle_t h;
    if (nvs_open("keeper", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "world", &W, sizeof W);
    nvs_commit(h);
    nvs_close(h);
}

void new_game()
{
    uint8_t speed = W.magic == MAGIC ? W.speed : (uint8_t)SP_GENTLE, vol = W.magic == MAGIC ? W.volume : 60, br = W.magic == MAGIC ? W.bright : 80;
    memset(&W, 0, sizeof W);
    W.magic = MAGIC;
    W.rng = esp_random() | 1;
    W.minutes = 15 * 60 + 30;   // day 1, half past three in the afternoon
    W.oil = 3; W.stock = 60; W.soot = 0.45f; W.weight = 0.3f;
    W.P = 1016; W.phase = 0.15f; W.rate = 0.4f; W.amp = 14;
    W.cloud = 0.3f; W.wind = 8; W.wdir = 250; W.swell = 0.25f;
    for (auto &b : W.barograph) b = W.P;
    W.rep = 30;
    W.speed = speed; W.volume = vol; W.bright = br;
    W.view = KV_GALLERY;
    W.yaw[KV_ISLAND] = 300; W.yaw[KV_GALLERY] = 250; W.yaw[KV_SHORE] = 285;
    W.pitch[KV_GALLERY] = -8; W.pitch[KV_SHORE] = 3;
    W.next_ship = 40;
    W.letters = 1; W.letter_new = 1;
    W.log_day = 1;
    for (int s = 0; s < 6; s++) W.log[s].done = 1;   // the slots before you came
    W.log[5].done = 0;
    open_night();
    journal("Day 1. Took over the Skerry light from Tam.");
    save();
}

void init()
{
    nvs_handle_t h;
    size_t n = sizeof W;
    bool ok = false;
    if (nvs_open("keeper", NVS_READONLY, &h) == ESP_OK) {
        ok = nvs_get_blob(h, "world", &W, &n) == ESP_OK && n == sizeof W && W.magic == MAGIC;
        nvs_close(h);
    }
    if (!ok) { memset(&W, 0, sizeof W); new_game(); }
    W.rest = 0;
    W.paused = 0;
}

}  // namespace game
