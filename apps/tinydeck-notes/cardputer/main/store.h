// TinyDeck Notes: the notes on the SD card, one plain-text file each in /sd/notes (the same folder
// the Etsy app's Notes tool uses). Pinned notes are listed in /sd/notes/.pinned.
#pragma once
#include <string>
#include <vector>
#include "notes_view.h"

namespace store {
using Row = nview::cp::Row;
void set_tz(int minutes);                         // local time = UTC + this
void scan(std::vector<Row> &rows);                // every note, pinned first, then the latest
bool load(const char *file, std::string &text);
bool save(const char *file, const std::string &text);   // written beside, then swapped in
void remove(const char *file);
std::string new_name();                           // a free name for a new note
bool pinned(const char *file);
void set_pinned(const char *file, bool on);
uint32_t mtime(const char *file);                 // local time, 0 if unknown
}
