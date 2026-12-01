#pragma once
#include "gfx.h"
namespace lcd {
void init();
LGFX_Device &dev();
void lock();
void unlock();
void brightness(int pct);
}
