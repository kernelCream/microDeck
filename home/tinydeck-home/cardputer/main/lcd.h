#pragma once
#include "gfx.h"
namespace lcd {
void release_frame_buffers();   // gives back the whole-frame push's DMA pieces (a heavy page draws in strips)
void init();
LGFX_Device &dev();
void lock();
void unlock();
void brightness(int pct);
}
