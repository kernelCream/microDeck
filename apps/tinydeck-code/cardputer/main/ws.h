// The workspace: the folder /sd/code on the SD card (the built-in examples are copied there on the
// first start). Without a card, the examples alone, read-only.
#pragma once
#include <string>
#include <vector>

namespace ws {
struct Entry { std::string name; bool dir; };
bool start();                                   // mounts the card; false: no card
bool have_card();
const char *root();                             // "/sd/code"
bool list(const std::string &dir, std::vector<Entry> &out);   // folders first, then files, by name
void all_files(std::vector<std::string> &out);  // every file under the root (paths relative to it), up to 400
bool read(const std::string &rel, std::string &out);
bool write(const std::string &rel, const std::string &text);
bool remove(const std::string &rel);
bool rename(const std::string &from, const std::string &to);
bool mkdir(const std::string &rel);
bool exists(const std::string &rel);
int restore_examples();                         // the built-in examples written back to examples/ (how many)
}
