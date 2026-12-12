#include "game.h"
#include "nvs.h"
#include "esp_timer.h"
#include "esp_partition.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include <string.h>
#include <math.h>

namespace game {

Settings S;
Car car;
Input in;
volatile int phase = PH_MENU;
volatile bool paused = false;
int stage_idx = 0;
volatile float race_t = 0, s_along = 0, road_d = 0, finish_t = 0, countdown = 0;
float split_t[2];
float penalty = 0;
volatile int cyd_fps = -1, cyd_ready = -1;
volatile bool new_pb = false;
volatile uint32_t phys_us = 0;

static SemaphoreHandle_t s_lock;   // held by the physics task while it steps (stage rebuilds wait for it)
static volatile bool s_reset_req = false, s_reset_pen = false;
static float s_off_time = 0;
static volatile bool s_need_save = false;

// ---------------------------------------------------------------- the ghost
// 6 samples a second: x, z (1/8 m), y (1/16 m), heading (1/65536 turn), pitch, roll (degrees)
struct GSample { int16_t x, z, y; uint16_t hdg; int8_t pitch, roll; };
constexpr int GHZ = 6, GMAX = 3200;   // almost 9 minutes
static GSample *s_rec, *s_play;
static int s_nrec = 0, s_nplay = 0;
static float s_rec_next = 0;
static const esp_partition_t *s_gpart;
constexpr uint32_t GSLOT = 0x8000;    // 32 KB per stage (8 stages in 256 KB)
struct GHeader { uint32_t magic; uint32_t n; float time; uint32_t seed; };
constexpr uint32_t GMAGIC = 0x52474831;   // "RGH1"

static void ghost_load(int stage)
{
    s_nplay = 0;
    if (!s_gpart || !s_play) return;
    GHeader h;
    if (esp_partition_read(s_gpart, stage * GSLOT, &h, sizeof h) != ESP_OK) return;
    if (h.magic != GMAGIC || h.n == 0 || h.n > GMAX || h.seed != STAGES[stage].seed) return;
    if (esp_partition_read(s_gpart, stage * GSLOT + sizeof h, s_play, h.n * sizeof(GSample)) != ESP_OK) return;
    s_nplay = (int)h.n;
}

static void ghost_save(int stage, float t)
{
    if (!s_gpart || !s_rec || s_nrec == 0) return;
    GHeader h = {GMAGIC, (uint32_t)s_nrec, t, STAGES[stage].seed};
    if (esp_partition_erase_range(s_gpart, stage * GSLOT, GSLOT) != ESP_OK) return;
    esp_partition_write(s_gpart, stage * GSLOT, &h, sizeof h);
    esp_partition_write(s_gpart, stage * GSLOT + sizeof h, s_rec, s_nrec * sizeof(GSample));
    // what was recorded is now the ghost
    memcpy(s_play, s_rec, s_nrec * sizeof(GSample));
    s_nplay = s_nrec;
}

static void ghost_record()
{
    if (!s_rec || s_nrec >= GMAX || race_t < s_rec_next) return;
    s_rec_next += 1.0f / GHZ;
    GSample &g = s_rec[s_nrec++];
    g.x = (int16_t)lrintf(car.pos.x * 8);
    g.z = (int16_t)lrintf(car.pos.z * 8);
    g.y = (int16_t)lrintf(car.pos.y * 16);
    g.hdg = (uint16_t)lrintf(car.heading_deg() / 360.0f * 65536);
    g.pitch = (int8_t)lrintf(car.pitch_deg());
    g.roll = (int8_t)lrintf(fmaxf(-127, fminf(127, car.roll_deg())));
}

bool have_ghost() { return s_nplay > 1; }

bool ghost_pose(float t, float *x, float *y, float *z, float *hdg, float *pitch, float *roll)
{
    if (s_nplay < 2 || t < 0) return false;
    float f = t * GHZ;
    int i = (int)f;
    if (i >= s_nplay - 1) return false;   // it has finished
    float k = f - i;
    const GSample &a = s_play[i], &b = s_play[i + 1];
    *x = (a.x + (b.x - a.x) * k) / 8.0f;
    *z = (a.z + (b.z - a.z) * k) / 8.0f;
    *y = (a.y + (b.y - a.y) * k) / 16.0f;
    int dh = (int16_t)(b.hdg - a.hdg);
    *hdg = (a.hdg + dh * k) / 65536.0f * 360.0f;
    *pitch = a.pitch + (b.pitch - a.pitch) * k;
    *roll = a.roll + (b.roll - a.roll) * k;
    return true;
}

// ---------------------------------------------------------------- medals, records
int medal_for(int st, float t)
{
    if (t <= 0 || st < 0 || st >= NSTAGES) return MD_NONE;
    const float *m = STAGES[st].medal;   // bronze, silver, gold, platinum
    if (t <= m[3]) return MD_PLATINUM;
    if (t <= m[2]) return MD_GOLD;
    if (t <= m[1]) return MD_SILVER;
    if (t <= m[0]) return MD_BRONZE;
    return MD_NONE;
}
const char *medal_name(int m)
{
    static const char *const N[] = {"-", "Bronze", "Silver", "Gold", "Platinum"};
    return N[m < 0 || m > 4 ? 0 : m];
}
uint16_t medal_colour(int m)
{
    static const uint16_t C[] = {0x6B4D, 0xCC27, 0xBDF7, 0xFEA0, 0x9F3F};
    return C[m < 0 || m > 4 ? 0 : m];
}
// the first two stages are open; each one after opens with a bronze on the one before
bool unlocked(int st) { return st < 2 || medal_for(st - 1, S.best[st - 1]) >= MD_BRONZE; }

int upcoming_notes(const PaceNote **out, float *dist, int n)
{
    const Stage &st = g_stage;
    int k = 0;
    float s = s_along;
    for (int i = 0; i < st.nnotes && k < n; i++) {
        const PaceNote &p = st.notes[i];
        if (p.s + fminf(p.len, 25.0f) < s) continue;   // passed (a corner stays shown while you're in it)
        out[k] = &p;
        dist[k] = p.s - s;
        k++;
    }
    return k;
}

// ---------------------------------------------------------------- the physics task
static void place_on_road(float s)
{
    const Stage &st = g_stage;
    RoadPt p = st.at(s);
    car.place(p.x, p.z, st.heading_at(s));
    s_along = s;
    road_d = 0;
    s_off_time = 0;
}

static void apply_assists()
{
    in.abs = S.assists != AS_OFF;
    in.tcs = S.assists == AS_FULL;
    in.manual = S.manual;
}

static void track_road()
{
    RoadHit r;
    if (g_stage.road(car.pos.x, car.pos.z, &r)) {
        // only small steps along the road count, so cutting across a switchback doesn't skip it
        if (fabsf(r.s - s_along) < 30) s_along = r.s;
        road_d = r.d;
    } else road_d = 99;
}

static void task(void *)
{
    const float dt = 0.005f;   // 200 Hz (500 on the Cardputer): this core has no FPU
    TickType_t last = xTaskGetTickCount();
    int tick = 0;
    for (;;) {
        vTaskDelayUntil(&last, pdMS_TO_TICKS(5));
        xSemaphoreTake(s_lock, portMAX_DELAY);
        if (!g_stage.pt || paused || phase == PH_LOADING) { xSemaphoreGive(s_lock); continue; }
        if (s_reset_req) {
            s_reset_req = false;
            place_on_road(fmaxf(g_stage.start_s - 6, s_along - 4));
            if (s_reset_pen && phase == PH_RACE) penalty += 5;
        }
        apply_assists();
        Input ci = in;
        if (phase == PH_MENU) { ci.throttle = 0; ci.brake = 1; ci.steer = 0; }
        if (phase == PH_COUNTDOWN) {
            // held on the line: the engine revs in neutral
            ci.brake = 1;
            ci.handbrake = 1;
            ci.neutral = true;
            countdown -= dt;
            if (countdown <= 0) {
                phase = PH_RACE;
                race_t = 0;
                car.gear = 1;
                s_rec_next = 0;
                s_nrec = 0;
            }
        }
        if (phase == PH_FINISHED) { ci.throttle = 0; ci.brake = 0.4f; }
        int64_t t0 = esp_timer_get_time();
        car.step(dt, ci);
        static uint32_t acc, n;
        acc += (uint32_t)(esp_timer_get_time() - t0);
        if (++n == 200) { phys_us = acc / n; acc = n = 0; }
        in.shift = ci.shift;   // the car consumes gear changes
        if (phase == PH_RACE) {
            race_t += dt;
            ghost_record();
        }
        if (++tick % 4 == 0) {   // 50 times a second
            track_road();
            const Stage &st = g_stage;
            if (phase == PH_RACE) {
                for (int k = 0; k < 2; k++)
                    if (split_t[k] == 0 && s_along >= st.split_s[k]) split_t[k] = race_t + penalty;
                if (s_along >= st.finish_s) {
                    finish_t = race_t + penalty;
                    phase = PH_FINISHED;
                    float &b = S.best[stage_idx];
                    new_pb = b == 0 || finish_t < b;
                    if (new_pb) {
                        s_need_save = true;
                        b = finish_t;
                        S.best_split[stage_idx][0] = split_t[0];
                        S.best_split[stage_idx][1] = split_t[1];
                    }
                }
                // automatic recovery: far off the road, or stuck on the roof
                bool lost = fabsf(road_d) > 28;
                s_off_time = lost ? s_off_time + 0.02f : 0;
                if (s_off_time > 2.0f || car.stuck_time > 3.0f) { s_reset_req = true; s_reset_pen = true; }
            }
        }
        xSemaphoreGive(s_lock);
        if (s_need_save) {
            // after the step (flash writes stall both cores' caches for a moment): the ghost, the records
            s_need_save = false;
            ghost_save(stage_idx, finish_t);
            save_settings();
        }
    }
}

void start()
{
    s_lock = xSemaphoreCreateMutex();
    s_rec = (GSample *)heap_caps_malloc(GMAX * sizeof(GSample), MALLOC_CAP_8BIT);
    s_play = (GSample *)heap_caps_malloc(GMAX * sizeof(GSample), MALLOC_CAP_8BIT);
    s_gpart = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "ghosts");
    if (!s_gpart) ESP_LOGW("game", "no ghosts partition");
    xTaskCreatePinnedToCore(task, "physics", 8192, nullptr, 20, nullptr, 0);
}

void snapshot(Car *c)
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *c = car;
    xSemaphoreGive(s_lock);
}

void load_stage(int idx)
{
    phase = PH_LOADING;
    xSemaphoreTake(s_lock, portMAX_DELAY);
    g_stage.release();
    stage_idx = idx;
    if (!g_stage.build(idx)) ESP_LOGE("game", "stage %d: out of memory", idx);
    ghost_load(idx);
    place_on_road(g_stage.start_s - 6);
    race_t = 0;
    finish_t = 0;
    penalty = 0;
    split_t[0] = split_t[1] = 0;
    new_pb = false;
    phase = PH_MENU;
    xSemaphoreGive(s_lock);
}

void go_countdown()
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    place_on_road(g_stage.start_s - 6);
    race_t = 0;
    finish_t = 0;
    penalty = 0;
    split_t[0] = split_t[1] = 0;
    new_pb = false;
    s_nrec = 0;
    countdown = 3.5f;
    phase = PH_COUNTDOWN;
    paused = false;
    xSemaphoreGive(s_lock);
}

void restart_stage() { go_countdown(); }

void reset_to_road(bool pen)
{
    s_reset_pen = pen;
    s_reset_req = true;
}

void to_menu()
{
    xSemaphoreTake(s_lock, portMAX_DELAY);
    phase = PH_MENU;
    paused = false;
    place_on_road(g_stage.start_s - 6);
    xSemaphoreGive(s_lock);
}

void load_settings()
{
    memset(&S, 0, sizeof S);
    S.version = 2;
    S.assists = AS_FULL;
    S.volume = 70;
    S.ghost = 1;
    nvs_handle_t h;
    if (nvs_open("rally", NVS_READONLY, &h) != ESP_OK) return;
    Settings t;
    size_t n = sizeof t;
    if (nvs_get_blob(h, "set", &t, &n) == ESP_OK && n == sizeof t && t.version == 2) S = t;
    nvs_close(h);
}

void save_settings()
{
    nvs_handle_t h;
    if (nvs_open("rally", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "set", &S, sizeof S);
    nvs_commit(h);
    nvs_close(h);
}

}  // namespace game
