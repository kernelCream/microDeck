#pragma once
#include <stdint.h>
namespace sdcard {
bool mount();
bool mounted();
bool unmount();
bool info(uint64_t *total, uint64_t *free_bytes);
void mkdirs();   // /sd/gbduo/{saves,guides,art}
}
