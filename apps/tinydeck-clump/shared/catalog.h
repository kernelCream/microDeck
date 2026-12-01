// Everything that can be rolled up: its size, how it collides, how it sounds, and how it looks
// (a few primitive parts, placed in percent of the object's own box so one recipe fits any size).
#pragma once
#include <stdint.h>

enum Prim : uint8_t {
    BOX, CYL, SPH, CONE, WEDGE, HEMI,   // CYL/CONE axis up; WEDGE: ridge along x at the top; HEMI: dome on a flat base
    CYLX, CYLZ, CONEX,                  // lying along x / z; CONEX points +x
};
// x, z: the part's centre in percent of the object's width/depth (0 = middle); y: centre height in percent
// of its height (0 = the ground). sx, sy, sz: the part's full size in percent. rx, ry, rz: rotation, 2-degree steps.
struct Part { uint8_t prim; int8_t x, y, z; uint8_t sx, sy, sz; int8_t rx, ry, rz; uint32_t rgb; };

enum Coll : uint8_t {
    C_BOX,      // the whole box
    C_CYL,      // an upright cylinder in the box
    C_SPH,      // an ellipsoid-ish sphere (radius: the mean half size)
    C_TABLE,    // a slab on top (the top 12%) and four legs: there is room underneath
    C_POLE,     // only a thin trunk (trees, lamp posts, umbrellas): the crown is overhead
    C_CHAIR,    // a seat halfway up, a back behind it, four legs
    C_TRACK,    // a slab with a low rail along each side (a toy track: it keeps you on)
};
enum : uint16_t {
    F_MOVER = 1,    // walks around (a path from the level)
    F_ANIMAL = 2, F_PERSON = 4, F_METAL = 8, F_FOOD = 16, F_TOY = 32, F_PLANT = 64, F_VEHICLE = 128, F_BUILDING = 256,
    F_FAST = 512,   // a quick mover
    F_SOFT = 1024,  // squashy: bounces you less
};

struct ObjType {
    const char *name;
    uint32_t dx, dy, dz;      // millimetres: width (x), height (y), depth (z)
    uint8_t coll;
    uint16_t flags;
    uint8_t nparts;
    const Part *parts;
};

#define OBJECT_LIST(X) \
    X(COIN) X(BUTTON) X(SUGAR) X(DIE) X(CANDY) X(GRAPE) X(CHERRY) X(CLIP) X(CAP) X(THIMBLE) X(BATTERY) X(CRAYON) \
    X(PENCIL) X(ERASER) X(SPOOL) X(MATCHBOX) X(SPOON) X(FORK) X(COOKIE) X(EGG) X(LEMON) X(APPLE) X(ORANGE) X(BANANA) \
    X(TEACUP) X(MUG) X(TOYCAR) X(DUCK) X(BLOCK_R) X(BLOCK_B) X(BLOCK_Y) X(CAN) X(CARTON) X(BOOK) X(SLIPPER) X(SNEAKER) \
    X(TEDDY) X(KETTLE) X(TOASTER) X(POTPLANT) X(CAT) X(MOUSE) X(CHAIR) X(TABLE) X(KBIN) X(BROOM) X(BUCKET) X(LOAF) \
    X(PINEAPPLE) X(MELON) X(YARN) X(CLOCK) X(RADIO) X(FRIDGE) X(CUPBOARD) X(STOVE) X(WASHER) X(DONUT) X(CHEESE) X(LADYBUG) \
    X(DAISY) X(TULIP) X(PEBBLE) X(ACORN) X(PINECONE) X(SNAIL) X(GNOME) X(WATERCAN) X(BEACHBALL) X(FRISBEE) X(HOSE) \
    X(PIGEON) X(HEDGEHOG) X(RABBIT) X(DOG) X(KID) X(BARROW) X(BICYCLE) X(BENCH) X(BUSH) X(YOUNGTREE) X(PICNIC) \
    X(KENNEL) X(SHED) X(TRAMPOLINE) X(PARASOL) X(DECKCHAIR) X(BBQ) X(SANDPIT) X(BIRDBATH) \
    X(SHOPPER) X(POSTMAN) X(JOGGER) X(GRANDPA) X(SCOOTER) X(MAILBOX) X(LAMPPOST) X(HYDRANT) X(TCONE) X(LITTERBIN) \
    X(STALL) X(CRATE) X(STREETTREE) X(CAR_R) X(CAR_B) X(TAXI) X(VAN) X(BUS) X(PHONEBOX) X(FOUNTAIN) X(HOUSE_A) X(HOUSE_B) \
    X(SHOP) X(TOWER) X(STATUE) X(KIOSK) \
    X(COW) X(SHEEP) X(HORSE) X(TRACTOR) X(TRUCK) X(COTTAGE) X(BARN) X(HAYBALE) X(PINE) X(OAK) X(BOULDER) X(WINDMILL) \
    X(LIGHTHOUSE) X(BOAT) X(FERRIS) X(CHURCH) X(APARTMENT) X(WATERTOWER) X(MAST) X(HILL) X(CASTLE) \
    X(PLANK) X(TRACK) X(RULER) X(DBATT) X(NINEV) X(PIGGY) X(PLATE) X(BOWL) X(CEREAL) X(LOOP) X(LOOP2) X(LOOP3) X(TOAST) \
    X(JAM) X(BUTTER) X(SALT) X(PEPPER) X(GLASSMILK) X(KNIFE) X(NAPKIN) X(NEWS) X(KEYS) X(PEA) X(BERRY) X(CRUMB) X(MARBLE) \
    X(BEAD) X(BEAD2) X(LEGO) X(LEGO2) X(LEGO3) X(PIN) X(MATCH) X(CUSHION) X(SINK) X(WCAB) X(WINDOW) X(WCLOCK) X(SHELF) \
    X(CATBED) X(PETBOWL) X(BAG) X(UMBRELLA) X(COOKIEJAR) X(CARROT) X(TOMATO) X(CHOPBOARD) X(SPICE) X(COLBOOK) X(ROBOT) \
    X(SOCK) X(STRAW) X(TISSUE) X(FRYPAN) X(FEGG) X(DOOR) X(PLANT2) \
    X(RICE) X(SPRINK_P) X(SPRINK_B) X(SPRINK_Y) X(SEED) X(PEPPERCORN) X(CHOCCHIP) X(POPCORN) X(RAISIN) X(STAPLE) X(SCREW) \
    X(NUT) X(WASHR) X(ANT) X(MALLOW_P) X(MALLOW_W) X(PILL) X(COFFEE) X(CORN) X(TBRICK_Y) X(TBRICK_W) X(GUMMY_R) X(GUMMY_G) \
    X(GUMMY_Y) X(PEANUT) X(ALMOND) X(DROP_R) X(DROP_B) X(DROP_Y) X(BELL) X(CHALK) X(SOLDIER) X(DINO) X(BOUNCY) X(CORK) X(JELLYBEAN) \
    X(SUGARX) X(MINIDIE) X(GUMBALL_R) X(GUMBALL_B) X(CROUTON) X(CCUBE) \
    X(DRAWERS) X(MICROWAVE) X(TOWEL) X(DISHRACK) X(CALENDAR) X(PLANK17)

#define X_ENUM(id) T_##id,
enum ObjId : uint8_t { OBJECT_LIST(X_ENUM) N_TYPES };
#undef X_ENUM

extern const ObjType TYPES[N_TYPES];

// how big a thing is for picking up: long thin things count less than their length (and stick out)
float type_size(int t);        // metres
float type_volume(int t);      // cubic metres, roughly (the parts' shapes)
float type_radius(int t);      // half the box's diagonal, metres
uint32_t type_color(int t);    // its main colour (part 0), for tiny far-off dots and the map

// which parts are made of what (procedural materials, see material.h): part 255 = every part
struct MatAssign { uint8_t type, part, mat; };
extern const MatAssign MAT_ASSIGN[];
extern const int N_MAT_ASSIGN;
