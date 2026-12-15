// TinyDeck Maps: how the map looks. The frame holds palette indexes, so the look is a palette (day or
// night) plus the widths of the lines at each zoom. Quiet, light colours in the manner of Apple's and
// Google's maps: warm grey land, soft greens and blues, white streets, amber motorways.
#pragma once
#include <stdint.h>
#include "mapfmt.h"

namespace mstyle {

// palette indexes
enum : uint8_t {
    C_LAND, C_WATER, C_PARK, C_FOREST, C_GRASS, C_CEMETERY, C_CAMPUS, C_HOSPITAL, C_INDUSTRIAL, C_COMMERCIAL,
    C_AIRPORT, C_APRON, C_PITCH, C_BUILDING,
    C_PATH, C_SERVICE, C_SERVICE_CASE, C_MINOR, C_MINOR_CASE, C_TERT, C_TERT_CASE, C_SEC, C_SEC_CASE, C_PRI, C_PRI_CASE,
    C_LINK, C_LINK_CASE, C_TRUNK, C_TRUNK_CASE, C_MOTOR, C_MOTOR_CASE, C_RAIL, C_SUBWAY, C_RIVER, C_RUNWAY,
    C_TUNNEL, C_TUNNEL_CASE,
    C_PIN, C_PIN_EDGE, C_PIN_DOT, C_POI_DOT, C_STATION_DOT, C_SCALE, C_SCALE_HALO, C_VIEW, C_SHADE,
    C_COUNT,
    // text ramps: 16 steps from the halo (+0) to the text (+15)
    R_ROAD = 64, R_PLACE = 80, R_HOOD = 96, R_WATER = 112, R_PARK = 128, R_POI = 144, R_UI = 160, R_MOTOR = 176,
};

// the touch controls and lists drawn over the map (the CYD): cards, their edge, icons, a picked row, and
// text ramps that fade from those backgrounds, so letters on them are smooth
enum : uint8_t { C_UI_CARD = 48, C_UI_EDGE, C_UI_ICON, C_UI_SEL, C_UI_FAINT, R_CARD = 192, R_CARDDIM = 208, R_SEL = 224 };
// you, from the GPS: the dot, its white edge, the accuracy circle, the beam ahead while moving, a dot gone stale
enum : uint8_t { C_ME = 53, C_ME_EDGE, C_ME_HALO, C_ME_BEAM, C_ME_STALE };
// trails: a marker's edge and its green; the dashed line and the light under it; a trail picked (and the
// part of it walked); a camp's marker; a warning (off the trail, the end button). R_WARN: red text on a card
enum : uint8_t { C_MARK_EDGE = 46, C_TRAIL_MARK = 47, C_TRAIL = 58, C_TRAIL_CASE, C_TRAIL_SEL, C_TRAIL_DONE, C_CAMP, C_WARN, R_WARN = 240 };

struct RGB { uint8_t r, g, b; };
struct Ramp { uint8_t idx; RGB halo, text; };

// ---------------------------------------------------------------- day
static const RGB DAY[C_COUNT] = {
    {244, 242, 238}, {166, 203, 239}, {205, 232, 193}, {196, 226, 184}, {216, 236, 207}, {214, 228, 208}, {238, 232, 244},
    {247, 226, 226}, {233, 230, 228}, {242, 235, 230}, {232, 232, 238}, {218, 218, 226}, {200, 230, 192}, {228, 224, 218},
    {214, 204, 192}, {255, 255, 255}, {222, 218, 211}, {255, 255, 255}, {214, 209, 201}, {255, 255, 255}, {207, 202, 194},
    {255, 255, 255}, {204, 198, 189}, {255, 248, 222}, {214, 202, 160}, {255, 230, 160}, {226, 186, 98}, {255, 226, 150},
    {222, 180, 88}, {255, 211, 120}, {214, 160, 60}, {190, 186, 180}, {168, 156, 214}, {166, 203, 239}, {206, 206, 216},
    {247, 245, 242}, {222, 218, 211},
    {234, 72, 61}, {255, 255, 255}, {255, 255, 255}, {150, 146, 142}, {128, 116, 196}, {60, 60, 64}, {255, 255, 255},
    {10, 132, 255}, {0, 0, 0},
};
static const Ramp DAY_RAMPS[] = {
    {R_ROAD, {255, 255, 255}, {92, 88, 84}},
    {R_PLACE, {246, 244, 240}, {44, 42, 40}},
    {R_HOOD, {246, 244, 240}, {124, 118, 112}},
    {R_WATER, {178, 211, 242}, {52, 104, 156}},
    {R_PARK, {214, 236, 204}, {58, 116, 56}},
    {R_POI, {246, 244, 240}, {104, 100, 96}},
    {R_UI, {255, 255, 255}, {60, 60, 64}},
    {R_MOTOR, {255, 255, 255}, {150, 100, 20}},
};

// ---------------------------------------------------------------- night
static const RGB NIGHT[C_COUNT] = {
    {28, 29, 33}, {28, 46, 70}, {30, 50, 36}, {28, 47, 33}, {32, 49, 38}, {32, 44, 37}, {42, 36, 48},
    {50, 35, 38}, {35, 35, 39}, {39, 36, 42}, {37, 38, 44}, {46, 47, 54}, {32, 55, 42}, {44, 45, 50},
    {64, 62, 60}, {56, 58, 63}, {36, 37, 41}, {62, 64, 70}, {38, 39, 43}, {70, 73, 80}, {40, 41, 46},
    {74, 77, 84}, {40, 41, 46}, {86, 89, 96}, {46, 47, 51}, {110, 94, 60}, {70, 60, 40}, {120, 102, 64},
    {76, 64, 42}, {140, 114, 62}, {88, 72, 40}, {76, 76, 82}, {96, 86, 150}, {28, 46, 70}, {58, 59, 66},
    {40, 41, 45}, {34, 35, 39},
    {255, 85, 72}, {28, 29, 33}, {255, 255, 255}, {120, 120, 128}, {130, 120, 210}, {220, 220, 226}, {0, 0, 0},
    {10, 132, 255}, {0, 0, 0},
};
static const Ramp NIGHT_RAMPS[] = {
    {R_ROAD, {30, 31, 35}, {176, 178, 186}},
    {R_PLACE, {24, 25, 29}, {232, 232, 236}},
    {R_HOOD, {24, 25, 29}, {150, 150, 158}},
    {R_WATER, {28, 46, 70}, {120, 162, 210}},
    {R_PARK, {30, 50, 36}, {126, 184, 124}},
    {R_POI, {24, 25, 29}, {160, 160, 168}},
    {R_UI, {0, 0, 0}, {230, 230, 236}},
    {R_MOTOR, {30, 31, 35}, {230, 190, 110}},
};

// the whole palette as RGB565 (pal[256])
inline void palette(uint16_t *pal, bool night)
{
    const RGB *base = night ? NIGHT : DAY;
    const Ramp *ramps = night ? NIGHT_RAMPS : DAY_RAMPS;
    auto c565 = [](int r, int g, int b) { return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)); };
    for (int i = 0; i < 256; i++) pal[i] = c565(255, 0, 255);
    for (int i = 0; i < C_COUNT; i++) pal[i] = c565(base[i].r, base[i].g, base[i].b);
    // the controls: white cards by day, dark grey ones by night
    static const RGB UI_DAY[5] = {{255, 255, 255}, {206, 204, 200}, {58, 58, 62}, {232, 232, 236}, {150, 150, 156}};
    static const RGB UI_NIGHT[5] = {{44, 44, 48}, {70, 70, 76}, {232, 232, 238}, {66, 66, 72}, {120, 120, 128}};
    const RGB *ui = night ? UI_NIGHT : UI_DAY;
    for (int i = 0; i < 5; i++) pal[C_UI_CARD + i] = c565(ui[i].r, ui[i].g, ui[i].b);
    static const RGB ME_DAY[5] = {{26, 115, 232}, {255, 255, 255}, {196, 218, 248}, {150, 190, 246}, {150, 150, 156}};
    static const RGB ME_NIGHT[5] = {{78, 150, 255}, {236, 236, 242}, {30, 50, 82}, {44, 82, 140}, {110, 110, 118}};
    const RGB *me = night ? ME_NIGHT : ME_DAY;
    for (int i = 0; i < 5; i++) pal[C_ME + i] = c565(me[i].r, me[i].g, me[i].b);
    static const RGB MARK_DAY[2] = {{255, 255, 255}, {52, 140, 72}}, MARK_NIGHT[2] = {{236, 236, 240}, {70, 165, 90}};
    static const RGB TRAIL_DAY[6] = {{176, 98, 32}, {255, 252, 244}, {255, 112, 0}, {26, 115, 232}, {196, 96, 40}, {220, 50, 40}};
    static const RGB TRAIL_NIGHT[6] = {{220, 150, 80}, {36, 34, 30}, {255, 140, 40}, {90, 160, 255}, {220, 120, 64}, {255, 90, 80}};
    const RGB *mk = night ? MARK_NIGHT : MARK_DAY, *tr = night ? TRAIL_NIGHT : TRAIL_DAY;
    for (int i = 0; i < 2; i++) pal[C_MARK_EDGE + i] = c565(mk[i].r, mk[i].g, mk[i].b);
    for (int i = 0; i < 6; i++) pal[C_TRAIL + i] = c565(tr[i].r, tr[i].g, tr[i].b);
    static const Ramp UI_RAMPS_DAY[4] = {{R_CARD, {255, 255, 255}, {28, 28, 30}}, {R_CARDDIM, {255, 255, 255}, {128, 128, 134}}, {R_SEL, {232, 232, 236}, {0, 0, 0}},
                                         {R_WARN, {255, 255, 255}, {200, 40, 30}}};
    static const Ramp UI_RAMPS_NIGHT[4] = {{R_CARD, {44, 44, 48}, {242, 242, 246}}, {R_CARDDIM, {44, 44, 48}, {150, 150, 158}}, {R_SEL, {66, 66, 72}, {255, 255, 255}},
                                           {R_WARN, {44, 44, 48}, {255, 110, 100}}};
    const Ramp *ur = night ? UI_RAMPS_NIGHT : UI_RAMPS_DAY;
    for (int k = 0; k < 4; k++)
        for (int s = 0; s < 16; s++) {
            float t = s / 15.0f;
            pal[ur[k].idx + s] = c565((int)(ur[k].halo.r + (ur[k].text.r - ur[k].halo.r) * t + 0.5f), (int)(ur[k].halo.g + (ur[k].text.g - ur[k].halo.g) * t + 0.5f),
                                      (int)(ur[k].halo.b + (ur[k].text.b - ur[k].halo.b) * t + 0.5f));
        }
    for (int k = 0; k < 8; k++) {
        const Ramp &r = ramps[k];
        for (int s = 0; s < 16; s++) {
            float t = s / 15.0f;
            pal[r.idx + s] = c565((int)(r.halo.r + (r.text.r - r.halo.r) * t + 0.5f), (int)(r.halo.g + (r.text.g - r.halo.g) * t + 0.5f),
                                  (int)(r.halo.b + (r.text.b - r.halo.b) * t + 0.5f));
        }
    }
}

// ---------------------------------------------------------------- lines
// fill width in px at display zoom 10, 12, 14, 16, 18 (between: straight in between; beyond: the end)
struct LineStyle { uint8_t fill, casing; float w[5]; };
inline const LineStyle &line(uint8_t cls)
{
    using namespace mapfmt;
    static const LineStyle NONE = {C_LAND, C_LAND, {0, 0, 0, 0, 0}};
    static const LineStyle TRAIL = {C_TRAIL, C_TRAIL_CASE, {0, 1.0f, 1.7f, 2.3f, 3.0f}};
    if (cls == L_TRAIL) return TRAIL;
    static const LineStyle S[] = {
        /* STREAM    */ {C_RIVER, C_RIVER, {0, 0, 0.8f, 1.3f, 2.4f}},
        /* RIVER     */ {C_RIVER, C_RIVER, {1.0f, 1.4f, 2.2f, 3.4f, 6}},
        /* RUNWAY    */ {C_RUNWAY, C_RUNWAY, {0, 1.2f, 3.5f, 11, 40}},
        /* PATH      */ {C_PATH, C_PATH, {0, 0, 0, 1.0f, 1.8f}},
        /* SERVICE   */ {C_SERVICE, C_SERVICE_CASE, {0, 0, 0, 2.0f, 5.0f}},
        /* MINOR     */ {C_MINOR, C_MINOR_CASE, {0, 0, 1.2f, 3.8f, 9}},
        /* RAIL      */ {C_RAIL, C_RAIL, {0, 1.0f, 1.1f, 1.5f, 2.2f}},
        /* SUBWAY    */ {C_SUBWAY, C_SUBWAY, {0, 1.0f, 1.3f, 1.8f, 2.6f}},
        /* TERTIARY  */ {C_TERT, C_TERT_CASE, {0, 1.0f, 2.5f, 5.0f, 11}},
        /* SECONDARY */ {C_SEC, C_SEC_CASE, {0, 1.3f, 2.9f, 5.6f, 12}},
        /* PRIMARY   */ {C_PRI, C_PRI_CASE, {1.0f, 1.8f, 3.3f, 6.2f, 13}},
        /* LINK      */ {C_LINK, C_LINK_CASE, {0, 1.0f, 1.9f, 3.8f, 8}},
        /* TRUNK     */ {C_TRUNK, C_TRUNK_CASE, {1.4f, 2.3f, 3.7f, 6.6f, 14}},
        /* MOTORWAY  */ {C_MOTOR, C_MOTOR_CASE, {1.7f, 2.7f, 4.2f, 7.2f, 15}},
    };
    if (cls < L_STREAM || cls > L_MOTORWAY) return NONE;
    return S[cls - L_STREAM];
}
inline float width(const LineStyle &s, float z)
{
    float t = (z - 10) / 2;
    if (t <= 0) return s.w[0];
    if (t >= 4) return s.w[4] * (1 + (t - 4) * 0.8f);
    int i = (int)t;
    float f = t - i;
    if (s.w[i] == 0 && f < 0.5f) return 0;   // a class appears at its zoom, it doesn't creep in
    return s.w[i] + (s.w[i + 1] - s.w[i]) * f;
}

inline uint8_t area_color(uint8_t cls)
{
    using namespace mapfmt;
    switch (cls) {
        case A_INDUSTRIAL: return C_INDUSTRIAL;
        case A_COMMERCIAL: return C_COMMERCIAL;
        case A_CAMPUS: return C_CAMPUS;
        case A_HOSPITAL: return C_HOSPITAL;
        case A_AIRPORT: return C_AIRPORT;
        case A_CEMETERY: return C_CEMETERY;
        case A_GRASS: return C_GRASS;
        case A_PARK: return C_PARK;
        case A_FOREST: return C_FOREST;
        case A_PITCH: return C_PITCH;
        case A_WATER: return C_WATER;
        case A_APRON: return C_APRON;
        case A_BUILDING: return C_BUILDING;
        default: return C_LAND;
    }
}

// the zoom a street's name shows from
inline float road_label_zoom(uint8_t cls)
{
    using namespace mapfmt;
    switch (cls) {
        case L_MOTORWAY: case L_TRUNK: return 11;
        case L_PRIMARY: return 13.5f;
        case L_SECONDARY: return 14.2f;
        case L_TERTIARY: return 15;
        case L_MINOR: return 15.6f;
        case L_RIVER: return 13;
        case L_SERVICE: case L_PATH: return 17;
        case L_TRAIL: return 15;
        default: return 99;
    }
}

}  // namespace mstyle
