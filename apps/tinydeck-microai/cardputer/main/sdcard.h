#pragma once
#include <stdint.h>
namespace sdcard {
bool mount();
bool mounted();
bool info(uint64_t *total, uint64_t *free_bytes, int *type);   // type 1 SD, 2 SDHC/SDXC
void mkdirs();   // /sd/microai, /sd/microai/chats
}
