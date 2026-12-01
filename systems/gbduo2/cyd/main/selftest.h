// The CYD firmware's self-test under QEMU (selftest.cpp): a leader on this chip, over a loopback.
#pragma once
#include <stdint.h>

namespace selftest {
void init();
void start();
int read(uint8_t *buf, int n, int ticks);    // what the leader sent (instead of the UART)
void to_leader(const uint8_t *p, int n);     // what the follower answers
}
