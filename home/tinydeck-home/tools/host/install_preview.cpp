// The install screens (shared/view_install.h) on the PC: both screens drawn to real scale on the deck, as the
// chips draw them (Core 1 in 15-row bands, Core 2 in 48-row strips), and each checked against a whole-frame
// render for seams. Also times a frame.
//   g++ -std=c++17 -O2 -w -DLGFX_LINUX_FB -DLGFX_USE_V1 -I../../cardputer/components/LovyanGFX/src -I../../shared \
//       -o build/install_preview install_preview.cpp build/liblgfx.a -lpthread
//   ./build/install_preview   -> out/install_<case>.ppm
#include <LovyanGFX.hpp>
#include "gfx.h"
#include "view_install.h"
#include <stdio.h>
#include <string.h>
#include <chrono>
#include <functional>

static void render(lgfx::LGFX_Sprite &whole, int band, const std::function<void(Gfx &)> &draw)
{
    int W = whole.width(), H = whole.height();
    lgfx::LGFX_Sprite b;
    b.setColorDepth(16);
    b.createSprite(W, band);
    for (int y = 0; y < H; y += band) {
        b.fillScreen(th::BG);
        Gfx g{&b, y};
        draw(g);
        int h = y + band > H ? H - y : band;
        memcpy((uint16_t *)whole.getBuffer() + y * W, b.getBuffer(), (size_t)W * h * 2);
    }
}

static int diff(lgfx::LGFX_Sprite &a, lgfx::LGFX_Sprite &b)
{
    int n = 0, N = a.width() * a.height();
    const uint16_t *p = (const uint16_t *)a.getBuffer(), *q = (const uint16_t *)b.getBuffer();
    for (int i = 0; i < N; i++) {
        uint16_t x = (uint16_t)(p[i] >> 8 | p[i] << 8), y = (uint16_t)(q[i] >> 8 | q[i] << 8);
        int dr = abs((x >> 11) - (y >> 11)) * 8, dg = abs(((x >> 5) & 63) - ((y >> 5) & 63)) * 4, db = abs((x & 31) - (y & 31)) * 8;
        if (dr > 16 || dg > 16 || db > 16) n++;
    }
    return n;
}

// the deck at S px a mm: the top screen, the gap, the bottom screen (off mm left)
static void save(const char *path, lgfx::LGFX_Sprite &top, lgfx::LGFX_Sprite &bot, const inst::Fit &fit)
{
    const float S = 10;
    int tw = (int)(57.6f * S), th_ = (int)(43.2f * S), bw = (int)(26.4f * S), bh = (int)(14.85f * S), gap = (int)(fit.gap * S);
    int W = tw + 80, H = th_ + gap + bh + 80;
    std::vector<uint8_t> img((size_t)W * H * 3, 0);
    for (size_t i = 0; i < img.size(); i += 3) img[i] = 40, img[i + 1] = 42, img[i + 2] = 46;   // the case
    auto put = [&](lgfx::LGFX_Sprite &s, int ox, int oy, int w, int h) {
        for (int y = 0; y < h; y++)
            for (int x = 0; x < w; x++) {
                uint16_t c = (uint16_t)s.readPixel(x * s.width() / w, y * s.height() / h);
                uint8_t *p = &img[((size_t)(oy + y) * W + ox + x) * 3];
                p[0] = (uint8_t)((c >> 11) << 3), p[1] = (uint8_t)(((c >> 5) & 63) << 2), p[2] = (uint8_t)((c & 31) << 3);
            }
    };
    int tx = 40, ty = 40;
    put(top, tx, ty, tw, th_);
    put(bot, tx + tw / 2 - bw / 2 - (int)(fit.off * S), ty + th_ + gap, bw, bh);
    FILE *f = fopen(path, "wb");
    fprintf(f, "P6\n%d %d\n255\n", W, H);
    fwrite(img.data(), 1, img.size(), f);
    fclose(f);
}

struct Case {
    const char *name;
    inst::View c1, c2;
};

int main()
{
    std::vector<Case> cases;
    auto base = [](inst::View v) { v.name = "Maps"; v.accent = th::c565(48, 209, 88); v.t = 0.37f; return v; };
    {   // Core 1 streaming Core 2's half
        Case c{"stream"};
        c.c1 = base({}), c.c2 = base({});
        c.c1.state = inst::CV_BUSY, c.c1.pct = 0.21f, c.c1.doing = "Sending to Core 2", c.c1.detail = "201 of 474 KB", c.c1.rate = "486 KB/s", c.c1.rate_sub = "5 Mbaud link", c.c1.flow = 1;
        c.c2.state = inst::CV_BUSY, c.c2.pct = 0.15f, c.c2.doing = "Receiving", c.c2.detail = "201 of 474 KB", c.c2.rate = "486 KB/s", c.c2.rate_sub = "5 Mbaud link", c.c2.flow = 1;
        cases.push_back(c);
    }
    {   // both writing their flash
        Case c{"write"};
        c.c1 = base({}), c.c2 = base({});
        c.c1.state = inst::CV_BUSY, c.c1.pct = 0.62f, c.c1.doing = "Installing on Core 1", c.c1.detail = "320 of 486 KB";
        c.c2.state = inst::CV_BUSY, c.c2.pct = 0.78f, c.c2.doing = "Installing", c.c2.detail = "320 of 474 KB";
        cases.push_back(c);
    }
    {   // Core 2 done, Core 1 still going
        Case c{"ready"};
        c.c1 = base({}), c.c2 = base({});
        c.c1.state = inst::CV_BUSY, c.c1.pct = 0.93f, c.c1.doing = "Installing on Core 1", c.c1.detail = "470 of 486 KB";
        c.c2.state = inst::CV_READY, c.c2.pct = 1, c.c2.doing = "Ready", c.c2.detail = "waiting for Core 1";
        cases.push_back(c);
    }
    {   // an app with nothing for Core 2
        Case c{"alone"};
        c.c1 = base({}), c.c2 = base({});
        c.c1.name = c.c2.name = "SnakeByte";
        c.c1.accent = c.c2.accent = th::c565(255, 159, 10);
        c.c1.state = inst::CV_BUSY, c.c1.pct = 0.4f, c.c1.doing = "Installing on Core 1", c.c1.detail = "700 of 1.67 MB";
        c.c2.state = inst::CV_NONE, c.c2.doing = "Not needed", c.c2.detail = "this app runs on Core 1";
        cases.push_back(c);
    }
    {
        Case c{"fail"};
        c.c1 = base({}), c.c2 = base({});
        c.c1.state = inst::CV_FAIL, c.c1.doing = "Couldn't install it", c.c1.detail = "Core 2 didn't answer", c.c1.rate = "Esc", c.c1.rate_sub = "goes back";
        c.c2.state = inst::CV_FAIL, c.c2.doing = "Stopped", c.c2.detail = "Core 2 didn't answer";
        cases.push_back(c);
    }
    lgfx::LGFX_Sprite bot, top, botw, topw;
    for (auto *s : {&bot, &botw}) s->setColorDepth(16), s->createSprite(240, 135);
    for (auto *s : {&top, &topw}) s->setColorDepth(16), s->createSprite(320, 240);
    int bad = 0;
    for (auto &c : cases) {
        render(bot, 15, [&](Gfx &g) { inst::draw_core1(g, c.c1); });
        render(botw, 135, [&](Gfx &g) { inst::draw_core1(g, c.c1); });
        render(top, 48, [&](Gfx &g) { inst::draw_core2(g, c.c2); });
        render(topw, 240, [&](Gfx &g) { inst::draw_core2(g, c.c2); });
        int d1 = diff(bot, botw), d2 = diff(top, topw);
        bad += d1 + d2;
        char path[64];
        snprintf(path, sizeof path, "out/install_%s.ppm", c.name);
        save(path, top, bot, c.c1.fit);
        // a frame's cost (the PC is ~10x a chip; compare with the other screens' numbers)
        auto t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 200; i++) { c.c2.t += 0.016f; render(top, 48, [&](Gfx &g) { inst::draw_core2(g, c.c2); }); }
        double us2 = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 200;
        t0 = std::chrono::steady_clock::now();
        for (int i = 0; i < 200; i++) { c.c1.t += 0.016f; render(bot, 15, [&](Gfx &g) { inst::draw_core1(g, c.c1); }); }
        double us1 = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 200;
        printf("%-7s band seams: core1 %d px, core2 %d px; a frame: core1 %.0f us, core2 %.0f us  -> %s\n", c.name, d1, d2, us1, us2, path);
    }
    // an empty frame, for scale
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 200; i++) render(top, 48, [&](Gfx &g) { g.text(160, 120, "x", th::f_body(), th::TEXT); });
    printf("baseline core2 frame %.0f us\n", std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count() / 200);
    return bad ? 1 : 0;
}
