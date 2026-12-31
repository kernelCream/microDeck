// A big file read from anywhere in it (the packs of Maps and the Academy).
#pragma once
#include "os.h"
#include "vfs.h"
#include <string>

struct CardFile {
    os::FileP f;
    uint32_t size = 0;
    bool open(const std::string &p)
    {
        f = nullptr, size = 0;
        vfs::Stat st;
        if (vfs::stat(p, &st) || !st.isreg() || vfs::open(p, os::RD, &f)) { f = nullptr; return false; }
        size = (uint32_t)st.size;
        return true;
    }
    size_t at(uint32_t off, void *b, size_t n)
    {
        if (!f || f->seek((long)off, 0) < 0) return 0;
        return more(b, n);
    }
    size_t more(void *b, size_t n)
    {
        size_t k = 0;
        while (f && k < n) { const long r = f->read((char *)b + k, n - k); if (r <= 0) break; k += (size_t)r; }
        return k;
    }
};
