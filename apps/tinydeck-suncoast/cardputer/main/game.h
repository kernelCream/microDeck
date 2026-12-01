// What the engine sound (TinyDeck Rally's sound.cpp) reads: the car you drive and its pedals.
#pragma once
#include "sim.h"
using phys::Car;
using phys::Wheel;
using namespace phys;   // the surfaces (SF_*)
namespace game {
enum { PH_PLAY, PH_LOADING };
struct Settings { int volume; };
extern Settings S;
extern volatile bool paused;
extern volatile int phase;
static Car &car = sim::W.p.car;
static Input &in = sim::W.p.in;
}
