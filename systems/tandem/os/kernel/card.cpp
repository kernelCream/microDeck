#include "card.h"
#include "bus.h"
#include "core1.h"
#include "os.h"
#include "port.h"
#include <algorithm>
#include <atomic>
#include <map>
#include <mutex>
#include <stdio.h>
#include <string.h>
#include <time.h>

namespace card {
using namespace bus;

struct Open {
    bool used = false;
    uint32_t h = 0, pos = 0, size = 0, mtime = 0;
    int flags = 0;
    uint8_t *ahead = nullptr;          // what was read past the last read: small reads don't each cross the link
    uint32_t at = 0, have = 0, gen = 0;
    uint32_t next = 0;                 // where the last request ended
    std::mutex mx;
};
static constexpr int FILES = 10;       // as many as Core 1 keeps (io_service.h)
static Open s_f[FILES];
static std::mutex s_mx;
// the folder listed last: `ls -l` and the Files app ask about every name in it right after
static std::string s_dir;
static std::map<std::string, Stat> s_known;
static uint32_t s_known_at;
static bool s_has;
static std::atomic<uint32_t> s_gen{0};      // counts changes to the card

static void forget() { s_gen++; std::lock_guard<std::mutex> lk(s_mx); s_has = false; s_known.clear(); }
static std::string tidy(const std::string &p)
{
    std::string s = p.empty() || p[0] != '/' ? "/" + p : p;
    while (s.size() > 1 && s.back() == '/') s.pop_back();
    return s;
}
static int ask(uint8_t op, const std::string &req, std::string *rep = nullptr) { return c1::rpc(op, req.data(), req.size(), rep, 6000); }
static void add(std::string &s, uint32_t v) { s.append((const char *)&v, 4); }
static Stat from(const char *p) { FStat f; memcpy(&f, p, sizeof f); return {f.size, f.mtime, f.dir != 0}; }
static Open *file(int fd) { return fd >= 0 && fd < FILES && s_f[fd].used ? &s_f[fd] : nullptr; }

int open(const std::string &path, int flags)
{
    int i = 0;
    {
        std::lock_guard<std::mutex> lk(s_mx);
        while (i < FILES && s_f[i].used) i++;
        if (i == FILES) return -EMFILE;
        s_f[i].used = true;
    }
    Open &f = s_f[i];
    std::string q, r;
    add(q, (uint32_t)(flags & 31));
    q += tidy(path);
    const int h = ask(OP_OPEN, q, &r);
    if (flags & (CREAT | TRUNC)) forget();
    if (h < 0 || r.size() < sizeof(FStat)) {
        std::lock_guard<std::mutex> lk(s_mx);
        f.used = false;
        return h < 0 ? h : -EIO;
    }
    const Stat s = from(r.data());
    f.h = (uint32_t)h, f.flags = flags, f.size = s.size, f.mtime = s.mtime, f.pos = 0, f.have = 0, f.next = 0;
    return i;
}

long read(int fd, void *buf, size_t n)
{
    Open *f = file(fd);
    if (!f || !(f->flags & RD)) return -EBADF;
    std::lock_guard<std::mutex> lk(f->mx);
    if (f->gen != s_gen) f->have = 0;   // something was written since: it may have been this file
    size_t done = 0;
    bool end = false;
    while (done < n) {
        if (f->pos >= f->at && f->pos < f->at + f->have) {
            const size_t k = std::min<size_t>(n - done, f->at + f->have - f->pos);
            memcpy((char *)buf + done, f->ahead + (f->pos - f->at), k);
            f->pos += (uint32_t)k, done += k;
            continue;
        }
        if (end) break;
        const uint32_t gen = s_gen;
        std::string q, r;
        // Reading on from there: a whole chunk. After a jump, what's wanted, to the end of its last sector: looking things up here
        // and there in a big file (maps) would wait for 4 KB each time.
        const uint32_t ask_n = f->pos == f->next ? (uint32_t)CHUNK : (uint32_t)std::min<size_t>(CHUNK, ((f->pos + (n - done) + 511) & ~(size_t)511) - f->pos);
        add(q, f->h), add(q, f->pos), add(q, ask_n);
        const int k = ask(OP_READ, q, &r);
        if (k < 0) return done ? (long)done : k;
        if (r.empty()) break;
        end = r.size() < ask_n;
        f->next = f->pos + (uint32_t)r.size();
        if (n - done >= r.size()) {     // straight to where it's wanted
            memcpy((char *)buf + done, r.data(), r.size());
            f->pos += (uint32_t)r.size(), done += r.size();
        } else {
            if (!f->ahead) f->ahead = (uint8_t *)port::big_alloc(CHUNK);
            if (!f->ahead) return done ? (long)done : -ENOMEM;
            memcpy(f->ahead, r.data(), r.size());
            f->at = f->pos, f->have = (uint32_t)r.size(), f->gen = gen;
        }
    }
    return (long)done;
}

long write(int fd, const void *buf, size_t n)
{
    Open *f = file(fd);
    if (!f || !(f->flags & WR)) return -EBADF;
    std::lock_guard<std::mutex> lk(f->mx);
    f->have = 0;
    if (f->flags & APPEND) f->pos = f->size;
    size_t done = 0;
    while (done < n) {
        const size_t k = std::min<size_t>(n - done, CHUNK);
        std::string q;
        q.reserve(k + 8);
        add(q, f->h), add(q, f->pos);
        q.append((const char *)buf + done, k);
        const int r = ask(OP_WRITE, q);
        if (r < 0) return done ? (long)done : r;
        f->pos += (uint32_t)r, done += (size_t)r;
        f->size = std::max(f->size, f->pos);
        f->mtime = 0;
        if ((size_t)r < k) return done ? (long)done : -ENOSPC;
    }
    forget();
    return (long)done;
}

long seek(int fd, long off, int whence)
{
    Open *f = file(fd);
    if (!f) return -EBADF;
    std::lock_guard<std::mutex> lk(f->mx);
    const long p = off + (whence == SEEK_CUR ? (long)f->pos : whence == SEEK_END ? (long)f->size : 0);
    if (p < 0) return -EINVAL;
    f->pos = (uint32_t)p;
    return p;
}
int fstat(int fd, Stat *st)
{
    Open *f = file(fd);
    if (!f) return -EBADF;
    *st = {f->size, f->mtime ? f->mtime : (uint32_t)time(nullptr), false};
    return 0;
}
int ftruncate(int fd, uint32_t size)
{
    Open *f = file(fd);
    if (!f) return -EBADF;
    std::lock_guard<std::mutex> lk(f->mx);
    std::string q;
    add(q, size), add(q, f->h);
    const int r = ask(OP_TRUNC, q + std::string(1, '\0'));
    if (!r) f->size = size, f->have = 0;
    forget();
    return r;
}
int sync(int fd)
{
    Open *f = file(fd);
    if (!f) return -EBADF;
    std::string q;
    add(q, f->h);
    return ask(OP_SYNC, q);
}
int close(int fd)
{
    Open *f = file(fd);
    if (!f) return -EBADF;
    int r = 0;
    {
        std::lock_guard<std::mutex> lk(f->mx);
        std::string q;
        add(q, f->h);
        r = ask(OP_CLOSE, q);
        port::big_free(f->ahead);
        f->ahead = nullptr, f->have = 0;
    }
    if (f->flags & WR) forget();
    std::lock_guard<std::mutex> lk(s_mx);
    f->used = false;
    return r;
}

int stat(const std::string &path, Stat *st)
{
    const std::string p = tidy(path);
    {
        std::lock_guard<std::mutex> lk(s_mx);
        const size_t e = p.rfind('/');
        if (s_has && os::millis() - s_known_at < 4000 && p.size() > 1 && p.compare(0, e ? e : 1, s_dir) == 0 && s_dir.size() == (e ? e : 1)) {
            auto it = s_known.find(p.substr(e + 1));
            if (it != s_known.end()) { *st = it->second; return 0; }   // (a name that isn't there may only be spelled another way: FAT doesn't mind case)
        }
    }
    std::string r;
    const int k = ask(OP_STAT, p, &r);
    if (k < 0) return k;
    if (r.size() < sizeof(FStat)) return -EIO;
    *st = from(r.data());
    return 0;
}

int list(const std::string &dir, std::vector<Entry> *v)
{
    const std::string d = tidy(dir);
    v->clear();
    for (;;) {
        std::string q, r;
        add(q, (uint32_t)v->size());
        const int k = ask(OP_LIST, q + d, &r);
        if (k < 0) return k;
        const size_t before = v->size();
        for (size_t i = 0; i + sizeof(FStat) < r.size();) {
            Entry e;
            e.st = from(&r[i]);
            i += sizeof(FStat);
            e.name.assign(&r[i], strnlen(&r[i], r.size() - i));
            i += e.name.size() + 1;
            v->push_back(std::move(e));
        }
        if (k == 0 || v->size() == before) break;
    }
    std::lock_guard<std::mutex> lk(s_mx);
    s_known.clear();
    s_dir = d, s_known_at = os::millis(), s_has = v->size() <= 1000;
    if (s_has) for (auto &e : *v) s_known[e.name] = e.st;
    return 0;
}

static int simple(uint8_t op, const std::string &q) { const int r = ask(op, q); forget(); return r < 0 ? r : 0; }
int mkdir(const std::string &path) { return simple(OP_MKDIR, tidy(path)); }
int unlink(const std::string &path) { return simple(OP_UNLINK, tidy(path)); }
int rmdir(const std::string &path) { return simple(OP_RMDIR, tidy(path)); }
int rename(const std::string &a, const std::string &b) { return simple(OP_RENAME, tidy(a) + std::string(1, '\0') + tidy(b)); }
int utime(const std::string &path, uint32_t t) { std::string q; add(q, t); return simple(OP_UTIME, q + tidy(path)); }
int truncate(const std::string &path, uint32_t size) { std::string q; add(q, size), add(q, ~0u); return simple(OP_TRUNC, q + tidy(path)); }
}
