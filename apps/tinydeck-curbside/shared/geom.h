// CURBSIDE: plain 2D maths for both chips and the PC. The world is in metres, x to the right and y
// down the screen (the CYD shows it 12 pixels to the metre); an angle a points along (cos a, sin a),
// so a positive turn is clockwise on the screen.
#pragma once
#include <math.h>
#include <stdint.h>

namespace cb {

constexpr float PI = 3.14159265f;
constexpr float PPM = 12;                       // CYD pixels per metre
constexpr float WORLD_W = 320 / PPM, WORLD_H = 240 / PPM;

struct V2 {
    float x = 0, y = 0;
    V2() {}
    V2(float a, float b) : x(a), y(b) {}
    V2 operator+(V2 o) const { return {x + o.x, y + o.y}; }
    V2 operator-(V2 o) const { return {x - o.x, y - o.y}; }
    V2 operator*(float k) const { return {x * k, y * k}; }
    V2 &operator+=(V2 o) { x += o.x, y += o.y; return *this; }
    V2 &operator-=(V2 o) { x -= o.x, y -= o.y; return *this; }
};
inline float dot(V2 a, V2 b) { return a.x * b.x + a.y * b.y; }
inline float cross(V2 a, V2 b) { return a.x * b.y - a.y * b.x; }
inline float len(V2 a) { return sqrtf(a.x * a.x + a.y * a.y); }
inline V2 perp(V2 a) { return {-a.y, a.x}; }    // a quarter turn clockwise on the screen
inline V2 dir(float a) { return {cosf(a), sinf(a)}; }
inline float wrap(float a)                      // to (-pi, pi]
{
    while (a > PI) a -= 2 * PI;
    while (a <= -PI) a += 2 * PI;
    return a;
}
inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
inline float fmn(float a, float b) { return a < b ? a : b; }
inline float fmx(float a, float b) { return a > b ? a : b; }
inline float smooth(float e0, float e1, float x)
{
    float t = clampf((x - e0) / (e1 - e0), 0, 1);
    return t * t * (3 - 2 * t);
}

// A frame: a position and the cosine and sine of its angle.
struct Frame {
    float x = 0, y = 0, c = 1, s = 0;
    Frame() {}
    Frame(float px, float py, float a) : x(px), y(py), c(cosf(a)), s(sinf(a)) {}
    V2 to_local(float wx, float wy) const { float dx = wx - x, dy = wy - y; return {dx * c + dy * s, -dx * s + dy * c}; }
    V2 to_world(float lx, float ly) const { return {x + lx * c - ly * s, y + lx * s + ly * c}; }
    V2 vec_world(float lx, float ly) const { return {lx * c - ly * s, lx * s + ly * c}; }
};

// signed distances (negative inside)
inline float sd_box(float px, float py, float hx, float hy, float r)   // a box rounded by r
{
    float qx = fabsf(px) - hx + r, qy = fabsf(py) - hy + r;
    float ox = qx > 0 ? qx : 0, oy = qy > 0 ? qy : 0;
    float in = qx > qy ? qx : qy;
    return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - r;
}
inline float sd_seg(float px, float py, float ax, float ay, float bx, float by)   // to a segment
{
    float dx = bx - ax, dy = by - ay, wx = px - ax, wy = py - ay;
    float l2 = dx * dx + dy * dy;
    float t = l2 > 1e-9f ? clampf((wx * dx + wy * dy) / l2, 0, 1) : 0;
    float ex = wx - dx * t, ey = wy - dy * t;
    return sqrtf(ex * ex + ey * ey);
}

// a small fast hash for textures and the level dressing (the same on every chip)
inline uint32_t hash2(int x, int y, uint32_t seed = 0)
{
    uint32_t h = (uint32_t)x * 0x8DA6B343u ^ (uint32_t)y * 0xD8163841u ^ seed * 0xCB1AB31Fu;
    h ^= h >> 13; h *= 0x85EBCA6Bu; h ^= h >> 16;
    return h;
}
struct Rng {
    uint32_t s;
    explicit Rng(uint32_t seed) : s(seed * 2654435761u + 12345u) {}
    uint32_t next() { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
    float f() { return (next() >> 8) * (1.0f / 16777216.0f); }          // 0..1
    float r(float lo, float hi) { return lo + (hi - lo) * f(); }
    int i(int n) { return (int)(next() % (uint32_t)n); }
};

}  // namespace cb
