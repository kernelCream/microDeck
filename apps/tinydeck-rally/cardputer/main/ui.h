// The Cardputer's screen while driving: the stage map with you and your ghost on it, the clock and
// split times, speed, gear and revs, the next pace note, damage and progress.
#pragma once
namespace ui {
void init();
void stage_changed();   // draw the new stage's map (once)
void render();          // ~30 times a second
void invalidate();
}
