// Times the home screens drawn as the chips draw them (bands), with the selection gliding, and the launch zoom.
#include <LovyanGFX.hpp>
#include "gfx.h"
#include "view_home.h"
#include "preview_pages.h"
#include <chrono>
#include <stdio.h>
template <class F> double timeit(int frames, F f)
{
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < frames; i++) { gfx_frame()++; f(i); }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / frames;
}
int main()
{
    lgfx::LGFX_Sprite cyd; cyd.setColorDepth(16); cyd.createSprite(320, 15);
    lgfx::LGFX_Sprite cp; cp.setColorDepth(16); cp.createSprite(240, 135);
    Status st = demo_status();
    CydHomeAnim an;
    printf("CYD dock glide    %.3f ms/frame\n", timeit(600, [&](int f) {
        int sel = (f / 20) % A_COUNT; an.pos = sel - 1 + (f % 20) / 20.0f;
        for (int b = 0; b < 16; b++) { cyd.fillScreen(0); Gfx g{&cyd, b * 15}; cyd_draw_home(g, st, sel, an); }
    }));
    printf("CYD launch zoom   %.3f ms/frame\n", timeit(600, [&](int f) {
        float k = (f % 30) / 30.0f;
        for (int b = 0; b < 16; b++) { cyd.fillScreen(0); Gfx g{&cyd, b * 15}; draw_tile(g, f / 30 % A_COUNT, 160, 104, (int)(92 + 40 * k), APPS[f / 30 % A_COUNT].accent, 1); }
    }));
    printf("CYD level         %.3f ms/frame\n", timeit(600, [&](int f) {
        CydData d;
        d.roll = 8 * sinf(f * 0.05f), d.pitch = 6 * cosf(f * 0.04f);
        for (int b = 0; b < 16; b++) { cyd.fillScreen(0); Gfx g{&cyd, b * 15}; cyd_draw_level(g, st, d, APPS[A_LEVEL].accent); }
    }));
    printf("Cardputer scroll  %.3f ms/frame\n", timeit(600, [&](int f) {
        int sel = (f / 15) % A_COUNT; float pos = sel - 1 + (f % 15) / 15.0f;
        cp.fillScreen(0); Gfx g{&cp, 0}; cp_draw_home(g, st, pos, sel);
    }));
    printf("cache: %d bytes\n", sdf::cache().bytes);
}
