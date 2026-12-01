// Procedural materials: patterns worked out per pixel from where on the object the pixel is (its own
// coordinates, so the pattern stays put as the object turns and rolls). No images, no memory.
// A pattern picks one of four colours a pixel: 0 the part's colour, 1 and 2 shades of it, 3 an accent.
#pragma once
#include <stdint.h>

enum : uint8_t {
    MT_NONE, MT_WOOD, MT_WOODFINE, MT_FABRIC, MT_KNIT, MT_FUR, MT_METAL, MT_BREAD, MT_DOTS, MT_DOTS_RED,
    MT_STRIPES, MT_GINGHAM, MT_PAPER, MT_TILE, MT_WALLPAPER, MT_CORK, MT_PAGES, MT_PLASTIC, MT_COUNT
};
enum : uint8_t { PK_GRAIN, PK_WEAVE, PK_STREAK, PK_SPECK, PK_DOTS, PK_STRIPE, PK_CHECK, PK_LINES, PK_GROUT, PK_WALLPAPER };

// how big (pixels) a step of each kind of pattern must be before its finest detail stops shimmering
static const float PK_MINPX[10] = {6, 4, 5, 1.6f, 3, 2, 2, 3.5f, 14, 5};

struct MatDef {
    uint8_t kind;      // PK_
    float cell;        // metres: the size of the pattern's step
    uint8_t k1, k2;    // colours 1 and 2: the part's colour times k/128
    uint32_t accent;   // colour 3 (0: the part's colour, lighter)
};
static const MatDef MATS[MT_COUNT] = {
    {PK_GRAIN, 1, 128, 128, 0},            // none
    {PK_GRAIN, 0.016f, 100, 114, 0},       // wood: grain lines with a wobble
    {PK_GRAIN, 0.006f, 104, 116, 0},       // fine wood (a chopping board, a pepper mill)
    {PK_WEAVE, 0.0025f, 106, 140, 0},      // woven fabric
    {PK_WEAVE, 0.005f, 96, 140, 0},        // knit (chunkier)
    {PK_SPECK, 0.0018f, 104, 120, 0},      // fur, felt
    {PK_STREAK, 0.0006f, 112, 146, 0},     // brushed metal
    {PK_SPECK, 0.0012f, 96, 116, 0x8A5420},   // bread, toast, cookies: a crumb with darker bits
    {PK_DOTS, 0.012f, 120, 120, 0xFFFFFF},    // white polka dots
    {PK_DOTS, 0.010f, 120, 120, 0xE83040},    // red polka dots
    {PK_STRIPE, 0.006f, 120, 120, 0xFFFFFF},  // white stripes
    {PK_CHECK, 0.008f, 120, 176, 0xFFFFFF},   // gingham
    {PK_LINES, 0.0035f, 70, 120, 0},          // a page of print
    {PK_GROUT, 0.1f, 160, 118, 0},            // wall tiles
    {PK_WALLPAPER, 0.12f, 118, 136, 0xFFF8E4},// wallpaper: soft stripes and a small diamond
    {PK_SPECK, 0.0008f, 100, 140, 0x8A5A30},  // cork
    {PK_STRIPE, 0.0008f, 112, 128, 0xE8E0D0}, // the pages of a book, edge on
    {PK_SPECK, 0.004f, 122, 134, 0},          // moulded plastic: a faint mottle
};
