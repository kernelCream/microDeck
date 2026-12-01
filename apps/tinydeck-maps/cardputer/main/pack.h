// TinyDeck Maps: the city packs on the SD card (/sd/maps/<City>/, made by tools/mkmap.py).
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string>
#include <vector>
#include "maprender.h"
#include "tilecache.h"

namespace pack {

struct City {
    std::string dir;      // /sd/maps/Atlanta
    std::string name;     // Latin-1, from the pack's header
    std::string region;   // from info.txt
    uint32_t bytes = 0;
};
void scan(std::vector<City> &out);          // sorted by name
uint32_t id_of(const std::string &dir);     // a short id for the pack (changes when the pack is rebuilt)

// one open map.tdm; each user keeps its own (the tile server's task, the overview)
class Reader {
public:
    mrender::Pack pk;
    std::string dir;
    bool open(const std::string &d);
    void close();
    bool is_open() const { return f != nullptr; }
    // the tile's bytes into buf (cap bytes): its size, 0 if it is empty, -1 on a read error
    int read(int li, int tx, int ty, uint8_t *buf, int cap);
    ~Reader() { close(); }

private:
    FILE *f = nullptr;
};

// tiles for the overview: read from the card when asked for, kept in a cache
class SdSource : public mrender::Source {
public:
    Reader rd;
    mcache::Cache cache;
    const mapfmt::Tile *tile(int li, int tx, int ty) override;
};

}  // namespace pack
