// counts the heap the app holds, and the most it ever held (to size things for the Cardputer)
#include <stdlib.h>
#include <new>
#include <stdio.h>
size_t g_cur, g_peak;
static void *take(size_t n) { size_t *p = (size_t *)malloc(n + 16); if (!p) throw std::bad_alloc(); p[0] = n; g_cur += n; if (g_cur > g_peak) g_peak = g_cur; return (char *)p + 16; }
static void give(void *q) { if (!q) return; size_t *p = (size_t *)((char *)q - 16); g_cur -= p[0]; free(p); }
void *operator new(size_t n) { return take(n); }
void *operator new[](size_t n) { return take(n); }
void operator delete(void *p) noexcept { give(p); }
void operator delete[](void *p) noexcept { give(p); }
void operator delete(void *p, size_t) noexcept { give(p); }
void operator delete[](void *p, size_t) noexcept { give(p); }
