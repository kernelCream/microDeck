// From the engine to Core 2. The service (service.h) says where the bytes go.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "groove.h"

namespace wire {
void send_all();
void send_global();
void send_params();
void send_param(int t, int p);
void send_step(int p, int t, int s);
void send_pattern(int p);
void toast(const char *msg);
void send_quest(const gv_quest_t &q);
void send_ghost(const uint8_t *m, int n);
void send_map(const uint8_t *stars, int n);
void send_progress(const void *p, size_t n);
}
