// TinyDeck Keeper: the view (voxel island, sea and sky), rendered a band of columns at a time.
// Plain C++: the host tests render the same frames to image files.
#pragma once
#include <stdint.h>
#include "keeper.h"

#define RW 320
#define RH 240

#if defined(ARDUINO) || defined(ESP_PLATFORM)
#include "esp_attr.h"
#define HOTDATA DRAM_ATTR
#else
#define HOTDATA
#endif

struct Camera {
    fv3 pos;            // eye
    fv3 f, r, u;        // forward, right, up (unit)
    float fpx;          // focal length in pixels
};

void render_begin(const Camera &cam, const kp_state_t &st);       // once a frame
void render_band(uint16_t *buf, int bx, int bw, int x0, int x1);   // a band of columns; a column range per core
void render_rebuild_now();                                          // build the maps at once (start-up, tests)
int render_memory_ok();                                             // 31 = every map allocated
float render_ground(float x, float z);
extern uint32_t g_rstat[3];                                         // left part: land+sky, objects, effects (us)
