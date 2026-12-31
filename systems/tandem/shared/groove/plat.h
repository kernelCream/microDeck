// The little Groove needs from where it runs: Core 1 or a PC.
#pragma once
#include <atomic>
#include <stddef.h>
#include <stdint.h>

namespace plat {
uint32_t millis();
uint32_t random();
void *fast_alloc(size_t n);   // zeroed, inside the chip: the audio reads and writes it for every sample
void fast_free(void *p);
}

// one writer, one reader, no locks: between the audio and the rest
template <class T, int N> struct Ring {
    T v[N];
    std::atomic<uint32_t> w{0}, r{0};
    bool put(const T &x) { const uint32_t a = w.load(std::memory_order_relaxed); if (a - r.load(std::memory_order_acquire) >= N) return false; v[a % N] = x; w.store(a + 1, std::memory_order_release); return true; }
    bool get(T *x) { const uint32_t a = r.load(std::memory_order_relaxed); if (a == w.load(std::memory_order_acquire)) return false; *x = v[a % N]; r.store(a + 1, std::memory_order_release); return true; }
};
