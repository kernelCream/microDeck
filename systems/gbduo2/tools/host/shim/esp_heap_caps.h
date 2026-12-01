// PC stand-in for ESP-IDF's heap_caps (the cores allocate with it).
#pragma once
#include <stdlib.h>
#define MALLOC_CAP_INTERNAL 0
#define MALLOC_CAP_8BIT 0
#define MALLOC_CAP_DMA 0
static inline void *heap_caps_calloc(size_t n, size_t s, int caps) { (void)caps; return calloc(n, s); }
static inline void *heap_caps_malloc(size_t s, int caps) { (void)caps; return malloc(s); }
