// Rally's renderer: z-buffered, Gouraud-shaded triangles, a band of rows at a time, by two threads at once.
//   land      nested grids round the camera (2 m cells near, 128 m far), kept and scrolled
//   road      a ribbon of its own with ruts and edge lines, so its edges stay crisp
//   trees     flat pictures, from a scrolling store of what stands beside the road
//   cars      yours, and the ghost of your best run
//   dust      thrown up by sliding wheels
// One frame: render_setup, the four render_parts (at once if you like), render_finish, then every band in any order.
#pragma once
#include <math.h>
#include <stdint.h>

namespace rally {

constexpr int MAXW = 320, MAXH = 216, BANDH = 12;   // a full window's content

// the car's measures, the same ones the physics uses
constexpr float RL_HP_Y = -0.15f, RL_HP_ZF = 1.28f, RL_HP_ZR = -1.22f, RL_REST = 0.34f, RL_WHEEL_R = 0.31f;

struct P3 {
    float x = 0, y = 0, z = 0;
    constexpr P3() {}
    constexpr P3(float a, float b, float c) : x(a), y(b), z(c) {}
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

// The car as it is drawn.
struct CarView {
    P3 pos, r, u, f;
    float comp[4], steer[4], spin[4];   // m, rad, rad
    uint8_t skid[4], surf[4];
    bool brake, reverse;
    float damage, speed;   // speed: m/s along the car
};

bool render_open();                       // takes its memory (about 180 KB); false: there isn't enough
void render_close();
void render_stage_changed();              // another stage was built: forget what's stored of the last
void render_livery(int r, int g, int b);  // the colour of the car's stripes
int render_setup(const Camera &cam, const CarView *car, const CarView *ghost, float dt, int w, int h);   // how many bands; 0: nothing to draw
void render_part(int part);               // 0 to 3
void render_finish();
void render_band(int band, int who, uint16_t *out, int stride);   // who: 0 or 1, which of the two threads; out: the whole picture
struct RenderStats { int tris, sprites, dust, road, cells; bool over; };
RenderStats render_stats();

}  // namespace rally
