// The link to the CYD: snapshots out, touches and frame rates in.
#pragma once
#include "umbra.h"
namespace wire {
void start();
void send_state(const um_state_t &s);
void send(uint8_t type, const void *p, int n);
bool connected();
// the finger on the CYD (logical 160x120 pixels)
struct Touch { bool down; int x, y; };
Touch touch();
bool take_tap(int *x, int *y);   // a second finger's tap (the CYD-S3), once
bool take_req();     // the CYD restarted and wants everything again
extern volatile uint16_t cyd_diag[13];
extern volatile uint8_t cyd_fps, cyd_render_ms, cyd_out_ms, cyd_mhz;
}
