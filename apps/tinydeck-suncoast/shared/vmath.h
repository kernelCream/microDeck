// Small vector and quaternion maths, shared by the simulation (Cardputer) and the renderer (CYD).
#pragma once
#include <math.h>
#include <stdint.h>

struct V3 {
    float x, y, z;
    V3() : x(0), y(0), z(0) {}
    V3(float a, float b, float c) : x(a), y(b), z(c) {}
    V3 operator+(const V3 &o) const { return {x + o.x, y + o.y, z + o.z}; }
    V3 operator-(const V3 &o) const { return {x - o.x, y - o.y, z - o.z}; }
    V3 operator-() const { return {-x, -y, -z}; }
    V3 operator*(float k) const { return {x * k, y * k, z * k}; }
    V3 &operator+=(const V3 &o) { x += o.x; y += o.y; z += o.z; return *this; }
    V3 &operator-=(const V3 &o) { x -= o.x; y -= o.y; z -= o.z; return *this; }
    V3 &operator*=(float k) { x *= k; y *= k; z *= k; return *this; }
};
static inline float dot(const V3 &a, const V3 &b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static inline V3 cross(const V3 &a, const V3 &b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
static inline float len(const V3 &a) { return sqrtf(dot(a, a)); }
static inline float len2(const V3 &a) { return dot(a, a); }
static inline V3 norm(const V3 &a) { float l = len(a); return l > 1e-12f ? a * (1.0f / l) : V3(0, 1, 0); }
static inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
static inline float lerpf(float a, float b, float t) { return a + (b - a) * t; }

struct Q4 {
    float w, x, y, z;
    Q4() : w(1), x(0), y(0), z(0) {}
    Q4(float W, float X, float Y, float Z) : w(W), x(X), y(Y), z(Z) {}
};
static inline Q4 qmul(const Q4 &a, const Q4 &b)
{
    return {a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z,
            a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y,
            a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w};
}
static inline Q4 qconj(const Q4 &a) { return {a.w, -a.x, -a.y, -a.z}; }
static inline Q4 qnorm(const Q4 &a)
{
    float l = sqrtf(a.w * a.w + a.x * a.x + a.y * a.y + a.z * a.z);
    if (l < 1e-9f) return Q4();
    l = 1 / l;
    return {a.w * l, a.x * l, a.y * l, a.z * l};
}
static inline Q4 qaxis(const V3 &axis, float ang)
{
    float s = sinf(ang * 0.5f);
    V3 n = norm(axis);
    return {cosf(ang * 0.5f), n.x * s, n.y * s, n.z * s};
}
static inline Q4 qyaw(float a) { return {cosf(a * 0.5f), 0, sinf(a * 0.5f), 0}; }
static inline V3 qrot(const Q4 &q, const V3 &v)
{
    // v + 2w(u x v) + 2 u x (u x v)
    V3 u(q.x, q.y, q.z);
    V3 t = cross(u, v) * 2.0f;
    return v + t * q.w + cross(u, t);
}
// the rotation as a matrix (rows), for transforming many points
struct M3 { float m[9]; };
static inline M3 qmat(const Q4 &q)
{
    float xx = q.x * q.x, yy = q.y * q.y, zz = q.z * q.z, xy = q.x * q.y, xz = q.x * q.z, yz = q.y * q.z, wx = q.w * q.x, wy = q.w * q.y, wz = q.w * q.z;
    M3 r;
    r.m[0] = 1 - 2 * (yy + zz); r.m[1] = 2 * (xy - wz);     r.m[2] = 2 * (xz + wy);
    r.m[3] = 2 * (xy + wz);     r.m[4] = 1 - 2 * (xx + zz); r.m[5] = 2 * (yz - wx);
    r.m[6] = 2 * (xz - wy);     r.m[7] = 2 * (yz + wx);     r.m[8] = 1 - 2 * (xx + yy);
    return r;
}
static inline V3 mmul(const M3 &a, const V3 &v) { return {a.m[0] * v.x + a.m[1] * v.y + a.m[2] * v.z, a.m[3] * v.x + a.m[4] * v.y + a.m[5] * v.z, a.m[6] * v.x + a.m[7] * v.y + a.m[8] * v.z}; }
static inline V3 mtmul(const M3 &a, const V3 &v) { return {a.m[0] * v.x + a.m[3] * v.y + a.m[6] * v.z, a.m[1] * v.x + a.m[4] * v.y + a.m[7] * v.z, a.m[2] * v.x + a.m[5] * v.y + a.m[8] * v.z}; }
static inline M3 mmul3(const M3 &a, const M3 &b)
{
    M3 r;
    for (int i = 0; i < 3; i++)
        for (int j = 0; j < 3; j++) r.m[i * 3 + j] = a.m[i * 3] * b.m[j] + a.m[i * 3 + 1] * b.m[3 + j] + a.m[i * 3 + 2] * b.m[6 + j];
    return r;
}
// quaternion <-> 4 x int16 (x 16384), for the link
static inline void q_pack(const Q4 &q, int16_t *o) { o[0] = (int16_t)lrintf(q.w * 16384); o[1] = (int16_t)lrintf(q.x * 16384); o[2] = (int16_t)lrintf(q.y * 16384); o[3] = (int16_t)lrintf(q.z * 16384); }
static inline Q4 q_unpack(const int16_t *o) { return qnorm(Q4(o[0] / 16384.0f, o[1] / 16384.0f, o[2] / 16384.0f, o[3] / 16384.0f)); }
