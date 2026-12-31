// The PC's stand-ins for the two boards.
#pragma once
#include <stdint.h>
#include <string>
namespace host {
void core1_start(double loss);            // the real IoService over a pretend wire; loss: the chance a byte is damaged
void key(int raw, bool down);
const uint16_t *lower();                  // what Core 1's screen shows
int light_top(); int light_lower();
void lay(int x, int y, int z);            // how the deck lies: what the motion sensor reads, mg
void cut_wire(bool on);                   // Core 1 unplugged
void ether_key();
bool png(const std::string &path, const uint16_t *px, int w, int h, int scale);
extern uint16_t shown[320 * 240];         // what Core 2's screen shows
}
