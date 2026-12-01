#pragma once
#define LGFX_USE_V1
#include <LovyanGFX.hpp>
namespace lcd {
void init();
LGFX_Device &dev();
void lock();
void unlock();
void brightness(int pct);
}
