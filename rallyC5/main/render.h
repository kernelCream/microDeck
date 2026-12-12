// TinyDeck Rally, the CYD's renderer: a small software rasterizer (z-buffered, Gouraud-shaded
// triangles) that draws the stage around the car a band of rows at a time. Plain C++: the host
// tests render the same frames to image files.
//
//   terrain   nested grids around the camera (2 m cells near, 64 m far), cached and scrolled
//   road      its own ribbon mesh with ruts and edge lines, so its edges stay crisp
//   trees     billboards from a scrolling cache of the stage's objects
//   car       a low-poly rally car with turning, steering, bouncing wheels; the ghost
//   dust      particles kicked up by sliding wheels
#pragma once
#include <stdint.h>
#include "rally.h"

// the C5 renders at half the screen's resolution and doubles every pixel on the way to the panel
#define RW 160
#define RH 120
#define BANDH 24

#if defined(ARDUINO) || defined(ESP_PLATFORM)
#include "esp_attr.h"
#define HOT IRAM_ATTR
#define HOTDATA DRAM_ATTR
#else
#define HOT
#define HOTDATA
#endif

struct P3 {
    float x = 0, y = 0, z = 0;
    P3() {}
    P3(float a, float b, float c) : x(a), y(b), z(c) {}
    P3 operator+(const P3 &o) const { return {x + o.x, y + o.y, z + o.z}; }
    P3 operator-(const P3 &o) const { return {x - o.x, y - o.y, z - o.z}; }
    P3 operator*(float k) const { return {x * k, y * k, z * k}; }
};
inline float pdot(const P3 &a, const P3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline P3 pcross(const P3 &a, const P3 &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
P3 pnorm(const P3 &a);

struct Camera {
    P3 pos, r, u, f;    // eye; right, up, forward (unit)
    float fpx;          // focal length in pixels
};

// The car as the CYD sees it (from the Cardputer's state packet, moved on to now).
struct CarView {
    P3 pos, r, u, f;
    float comp[4], steer[4], spin[4];   // m, rad, rad
    uint8_t skid[4], surf[4];
    bool brake, reverse;
    float damage;
};

void render_init();                       // allocates; false-y render_memory_ok() if it could not
int render_memory_ok();
void render_stage_changed();              // the stage was (re)built: drop every cache
void render_begin(const Camera &cam, const CarView *car, const CarView *ghost, float dt);
// the same in steps: setup, then part 0 and part 1 (on the two cores at once), then finish
void render_begin_setup(const Camera &cam, const CarView *car, const CarView *ghost, float dt);
void render_begin_part(int part);
void render_begin_finish();
// rows [by, by + BANDH) into buf (RW x BANDH, byte-swapped RGB565), columns [x0, x1) only (each
// core takes its own part of the band)
void render_band(uint16_t *buf, int by, int x0, int x1);
uint16_t rgb(int r, int g, int b);        // byte-swapped RGB565
void render_stats(int *tris, int *trees, int *parts);
void render_microbench(uint16_t *buf);    // the benchmark build: prints what the basic operations cost
extern uint32_t g_rus[4];   // microseconds: begin part 0, part 1, finish
extern uint32_t g_rband[6];               // core 1's part of the bands: sky, car, road, sprites, terrain, shadow+dust                 // microseconds: [0] caches, [1] transform, [2] objects, [3] particles
extern uint32_t g_rt[8];   // the C5's profile: near levels fill, transform, trees, objects; far levels fill, transform, road
