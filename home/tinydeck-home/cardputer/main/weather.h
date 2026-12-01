// The weather for the Home screen (Settings > Weather sets the place).
#pragma once
#include "model.h"

namespace weather {
void start();
void set_city(const char *name);   // looked up in the background (needs Wi-Fi)
void clear();
const char *city();                // "" when none is set
bool fahrenheit();
void set_fahrenheit(bool f);
void fill(Weather &w);             // the latest, for the status the screens draw
}
