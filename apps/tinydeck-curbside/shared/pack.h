// CURBSIDE: a go at a level -> the CYD's frame state (both the Cardputer and the PC tests use it).
#pragma once
#include "game.h"
#include "pk.h"

namespace cb {
// extra: PF_LOCKED / PF_NEWBEST / PF_TITLE; best, need: the menu's stars. Returns the bytes written.
int pack_state(const Game &g, uint8_t extra, uint8_t best, uint8_t need, uint8_t *out);
}
