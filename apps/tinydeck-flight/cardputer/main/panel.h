#pragma once
namespace panel {
void init();
void render();       // ~30 fps
void next_page();
int page();
void map_zoom(int d);
void invalidate();
}
