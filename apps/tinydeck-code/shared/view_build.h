// The Cardputer's side of the picture: the messages that tell the CYD what to show, built from a
// buffer. Each row's message is hashed so only rows that changed go over the wire.
#pragma once
#include "code.h"
#include "editor.h"

struct ViewOpts {
    bool focus;                 // the editor has the keyboard
    const char *find;           // a search to highlight (or null)
    bool find_case;
    bool running;
};
// one row's message (returns its length)
int vb_row(Buffer &b, int r, const ViewOpts &o, uint8_t *out);
// the state message: tabs, cursor, brackets
int vb_state(Buffer *b, Buffer *const *tabs, int ntabs, int active, uint8_t mode, const ViewOpts &o, uint8_t errors, uint8_t warnings, uint8_t seq,
             uint8_t *out);
// the minimap (all CD_MINI_H rows)
int vb_mini(Buffer &b, uint8_t *out);
uint32_t vb_hash(const uint8_t *p, int n);
