// The Cardputer's astronomy (Astronomy Engine, MIT, (c) Don Cross): the view packet for a moment and a
// place. Plain C++ so the PC tests use the same code.
#pragma once
#include "sky.h"
#include "astronomy.h"

// fills m, the bodies and nbody of v (the caller sets the view direction, field and flags)
void sky_compute(sk_view_t &v, astro_time_t t, double lat, double lon, bool bodies);
// UTC time from a unix time (seconds)
astro_time_t sky_time_from_unix(double unix_s);
