#include "sound.h"
#include <stdio.h>
namespace sound { int counts[S_COUNT]; void start(){} void play(int s, float, float){ if (s>=0&&s<S_COUNT) counts[s]++; } void roll(float, float){} void music(int){} void volume(int){} void music_level(int){} }
