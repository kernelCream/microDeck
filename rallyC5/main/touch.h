// The CST816D capacitive touch panel (one finger), polled over I2C, mapped to the landscape screen.
//
// The panel's own axes don't say which way round it is fitted, so a two-tap setup on the first boot
// works out the mapping (swap, direction and scale) and keeps it in NVS.
#pragma once
#include <stdint.h>

namespace touch {

struct Cal {
    uint8_t swap;       // screen x comes from the panel's y
    float ax, bx, ay, by;   // screen = a * panel + b
};

bool init();                          // false: no touch controller answered
bool ok();
bool raw(int *px, int *py);           // panel coordinates, finger down
bool read(int *x, int *y);            // screen coordinates (320 x 240), finger down
void set_cal(const Cal &c);
const Cal &cal();
bool have_cal();                      // a saved setup was loaded
void set_flip(bool f);                // the screen is turned 180 degrees
void inject(bool down, int x, int y); // the test console: a finger at screen (x, y), or lifted
uint32_t last_ms();                   // when the finger was last down (or injected)

}  // namespace touch
