// The view out of the windshield, rendered a band of columns at a time into a small buffer (the
// CYD has no room for a whole frame). Plain C++ with no Arduino in it: the host tests render the same
// frames to image files.
#pragma once
#include <stdint.h>
#include "flight.h"

#define RW 320
#define RH 240

// Optional: put hot code in internal RAM (USE_IRAM). Hot constant tables always live in RAM so
// they don't compete with code for the flash cache.
#if defined(ARDUINO) || defined(ESP_PLATFORM)
#include "esp_attr.h"
#define HOTDATA DRAM_ATTR
#ifdef USE_IRAM
#define HOT IRAM_ATTR
#else
#define HOT
#endif
#else
#define HOT
#define HOTDATA
#endif

struct Camera {
    fv3 pos;            // eye, world (x east, y up, z north)
    fv3 f, r, u;        // forward, right, up (unit)
    float fpx;          // focal length in pixels
    int tod;            // 0 day, 1 sunset
};

struct Scene {
    const fl_state_t *st;   // the airplane (for the chase/tower model and PAPI colours)
    bool draw_plane;        // chase/tower views
    bool cockpit;           // draw the cockpit frame
    float hdg_shown;        // the wet compass
    int weather;            // 0 clear, 1 scattered, 2 broken, 3 overcast
    float look_yaw;         // cockpit: looking sideways shows the door window
    int detail;             // 0 fast, 1 balanced, 2 sharp (how many columns are marched all the way out)
};

void render_begin(const Camera &cam, const Scene &sc);           // once per frame: scroll the land's maps, project the objects
// One band of columns [bx, bx+bw) into buf (bw wide, RH tall, RGB565 byte-swapped); each core
// takes its own column range [x0, x1) of it.
void render_band(uint16_t *buf, int bx, int bw, int x0, int x1);
float render_ground(float x, float z);
int render_memory_ok();
void render_rebuild_now();   // the next frame builds the maps at once (no gradual rebuild)   // 127 = everything allocated                          // the land's height (for the cameras)
uint16_t rgb(int r, int g, int b);                              // byte-swapped RGB565
// time spent in the left-part calls of render_band, in microseconds: [0] land+sky, [1] objects, [2] cockpit
extern uint32_t g_rstat[3];
// benchmark builds: nanoseconds per call of the inner functions, printed with printf
void render_microbench();
int render_poly_count();
