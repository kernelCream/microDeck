#pragma once
#include <stdlib.h>
#define MALLOC_CAP_INTERNAL 1
#define MALLOC_CAP_DMA 2
#define MALLOC_CAP_8BIT 4
static inline size_t heap_caps_get_free_size(int) { return 250 * 1024; }
static inline void *heap_caps_malloc(size_t n, int) { return malloc(n); }
