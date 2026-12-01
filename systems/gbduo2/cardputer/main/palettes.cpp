// Palette data: the Game Boy Color boot ROM's assignments, as tabulated in Peanut-GB's SDL example
// (MIT), RGB555 in OBJ0, OBJ1, BG order.
#include "palettes.h"
#include <string.h>

typedef uint16_t P3[3][4];

#define SAME(a, b, c, d) {{a, b, c, d}, {a, b, c, d}, {a, b, c, d}}

static const P3 GBC_MANUAL[12] = {
    SAME(0x7FFF, 0x2BE0, 0x7D00, 0x0000),                                                     // Right
    SAME(0x7FFF, 0x7FE0, 0x7C00, 0x0000),                                                     // A+Down
    SAME(0x7FFF, 0x7EAC, 0x40C0, 0x0000),                                                     // Up
    SAME(0x0000, 0x0210, 0x7F60, 0x7FFF),                                                     // B+Right
    SAME(0x7FFF, 0x5294, 0x294A, 0x0000),                                                     // B+Left
    SAME(0x7FF4, 0x7E52, 0x4A5F, 0x0000),                                                     // Down
    {{0x7FFF, 0x7EAC, 0x40C0, 0x0000}, {0x7FFF, 0x7EAC, 0x40C0, 0x0000}, {0x7F98, 0x6670, 0x41A5, 0x2CC1}},  // B+Up
    {{0x7FFF, 0x7E10, 0x48E7, 0x0000}, {0x7FFF, 0x7E10, 0x48E7, 0x0000}, {0x7FFF, 0x3FE6, 0x0198, 0x0000}},  // A+Right
    {{0x7FFF, 0x7E10, 0x48E7, 0x0000}, {0x7FFF, 0x7EAC, 0x40C0, 0x0000}, {0x7FFF, 0x463B, 0x2951, 0x0000}},  // A+Left
    {{0x7FFF, 0x3FE6, 0x0200, 0x0000}, {0x7FFF, 0x329F, 0x001F, 0x0000}, {0x7FFF, 0x7E10, 0x48E7, 0x0000}},  // A+Up
    {{0x7FFF, 0x7E10, 0x48E7, 0x0000}, {0x7FFF, 0x3FE6, 0x0200, 0x0000}, {0x7FFF, 0x329F, 0x001F, 0x0000}},  // Left
    {{0x7FFF, 0x329F, 0x001F, 0x0000}, {0x7FFF, 0x3FE6, 0x0200, 0x0000}, {0x7FFF, 0x7FE0, 0x3D20, 0x0000}},  // B+Down
};
static const char *const MANUAL_NAMES[12] = {
    "Color: Right", "Color: A+Down", "Color: Up", "Color: B+Right", "Color: B+Left", "Color: Down",
    "Color: B+Up", "Color: A+Right", "Color: A+Left", "Color: A+Up", "Color: Left", "Color: B+Down",
};

struct Auto {
    uint8_t n;
    uint8_t hashes[8];
    P3 p;
};
static const Auto AUTO[] = {
    {2, {0x71, 0xFF}, SAME(0x7FFF, 0x7E60, 0x7C00, 0x0000)},                       // Balloon Kid, Tetris Blast
    {3, {0x15, 0xDB, 0x95}, SAME(0x7FFF, 0x7FE0, 0x7C00, 0x0000)},                 // Pokemon Yellow, Tetris
    {1, {0x19}, {{0x7FFF, 0x7E10, 0x48E7, 0}, {0x7FFF, 0x7E10, 0x48E7, 0}, {0x7FFF, 0x7E60, 0x7C00, 0}}},   // Donkey Kong
    {3, {0x61, 0x45, 0xD8}, {{0x7FFF, 0x7E10, 0x48E7, 0}, {0x7FFF, 0x329F, 0x001F, 0}, {0x7FFF, 0x329F, 0x001F, 0}}},  // Pokemon Blue
    {1, {0x14}, {{0x7FFF, 0x3FE6, 0x0200, 0}, {0x7FFF, 0x7E10, 0x48E7, 0}, {0x7FFF, 0x7E10, 0x48E7, 0}}},   // Pokemon Red
    {1, {0x8B}, {{0x7FFF, 0x7E10, 0x48E7, 0}, {0x7FFF, 0x329F, 0x001F, 0}, {0x7FFF, 0x3FE6, 0x0200, 0}}},   // Pokemon Red Star
    {4, {0x27, 0x49, 0x5C, 0xB3}, {{0x7D8A, 0x6800, 0x3000, 0}, {0x001F, 0x7FFF, 0x7FEF, 0x021F}, {0x527F, 0x7FE0, 0x0180, 0}}},  // Kirby
    {4, {0x18, 0x6A, 0x4B, 0x6B}, {{0x7F08, 0x7F40, 0x48E0, 0x2400}, {0x7FFF, 0x2EFF, 0x7C00, 0x001F}, {0x7FFF, 0x463B, 0x2951, 0}}},  // DK Land
    {1, {0x70}, {{0x7FFF, 0x03E0, 0x1A00, 0x0120}, {0x7FFF, 0x329F, 0x001F, 0x001F}, {0x7FFF, 0x7E10, 0x48E7, 0}}},  // Link's Awakening
    {8, {0x01, 0x10, 0x29, 0x52, 0x5D, 0x68, 0x6D, 0xF6}, {{0x7FFF, 0x329F, 0x001F, 0}, {0x7FFF, 0x3FE6, 0x0200, 0}, {0x7FFF, 0x7EAC, 0x40C0, 0}}},  // Mega Man & co
};

// Fixed palettes as RGB888, one set of four for all three layers.
struct Fixed {
    const char *name;
    uint32_t c[4];
};
static const Fixed FIXED[] = {
    {"Original green", {0x9BBC0F, 0x8BAC0F, 0x306230, 0x0F380F}},
    {"Pocket", {0xC4CFA1, 0x8B956D, 0x4D533C, 0x1F1F1F}},
    {"Grey", {0xFFFFFF, 0xAAAAAA, 0x555555, 0x000000}},
    {"Light (teal)", {0x00B581, 0x009A71, 0x00694A, 0x004F3B}},
};
static const int NFIXED = sizeof FIXED / sizeof FIXED[0];

int pal_count() { return 1 + NFIXED + 12; }

const char *pal_name(int i)
{
    if (i <= 0) return "Auto (Color)";
    if (i <= NFIXED) return FIXED[i - 1].name;
    if (i < pal_count()) return MANUAL_NAMES[i - 1 - NFIXED];
    return "?";
}

static uint16_t from555(uint16_t c)
{
    uint16_t r = c & 31, g = (c >> 5) & 31, b = (c >> 10) & 31;
    uint16_t v = (uint16_t)(r << 11 | (g << 1 | g >> 4) << 5 | b);
    return (uint16_t)(v >> 8 | v << 8);
}

static uint16_t from888(uint32_t c)
{
    uint16_t v = (uint16_t)(((c >> 8) & 0xF800) | ((c >> 5) & 0x07E0) | ((c >> 3) & 0x1F));
    return (uint16_t)(v >> 8 | v << 8);
}

void pal_apply(int sel, uint8_t hash, uint16_t out[12])
{
    if (sel > 0 && sel <= NFIXED) {
        for (int i = 0; i < 12; i++) out[i] = from888(FIXED[sel - 1].c[i & 3]);
        return;
    }
    const P3 *p = nullptr;
    if (sel > NFIXED && sel < pal_count()) p = &GBC_MANUAL[sel - 1 - NFIXED];
    else {
        for (auto &a : AUTO)
            for (int k = 0; k < a.n; k++)
                if (a.hashes[k] == hash) p = &a.p;
        if (!p) p = &GBC_MANUAL[7];   // unknown title: the Color's default for non-Nintendo games
    }
    for (int l = 0; l < 3; l++)
        for (int i = 0; i < 4; i++) out[l * 4 + i] = from555((*p)[l][i]);
}
