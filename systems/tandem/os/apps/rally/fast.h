#pragma once
// Reciprocal, root and floor with the ESP32-S3's own instructions. The compiler calls a library for each of these (a
// division is some fifty instructions there), and a picture takes thousands. Good to the last bit or two; not for 0.
#include <math.h>
#include <stdint.h>

namespace rally {

#if defined(__XTENSA__)
inline float inv(float x)
{
    float y, e;
    asm("recip0.s %0, %2\n const.s %1, 1\n msub.s %1, %2, %0\n madd.s %0, %0, %1\n"
        "const.s %1, 1\n msub.s %1, %2, %0\n madd.s %0, %0, %1" : "=&f"(y), "=&f"(e) : "f"(x));
    return y;
}
inline float inv_root(float x)
{
    float y;
    asm("rsqrt0.s %0, %1" : "=f"(y) : "f"(x));
    const float h = x * 0.5f;
    y = y * (1.5f - h * y * y);
    return y * (1.5f - h * y * y);
}
inline float root(float x) { return x > 1e-30f ? x * inv_root(x) : 0; }
inline int ifloor(float x) { int i; asm("floor.s %0, %1, 0" : "=a"(i) : "f"(x)); return i; }
inline int ceil_int(float x) { int i; asm("ceil.s %0, %1, 0" : "=a"(i) : "f"(x)); return i; }   // (stops at the ends of int)
#else
inline float inv(float x) { return 1 / x; }
inline float inv_root(float x) { return 1 / sqrtf(x); }
inline float root(float x) { return sqrtf(x); }
inline int ifloor(float x) { return (int)floorf(x); }
inline int ceil_int(float x) { x = x > 1e9f ? 1e9f : x < -1e9f ? -1e9f : x; const int i = (int)x; return i + (x > (float)i); }
#endif

}
