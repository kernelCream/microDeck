#include "vfs.h"
#include "procfs.h"
#include "port.h"
#include <mutex>
#include <unordered_map>
#include <algorithm>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <fcntl.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <utime.h>

namespace vfs {

// ---------------------------------------------------------------- metadata
struct Meta {
    unsigned mode;   // type | perms (T_LNK for links)
    int uid, gid;
    std::string link;
};
static std::unordered_map<std::string, Meta> g_meta;
static std::recursive_mutex g_mmx;
static bool g_dirty = false;
static const char *META_NAME = "/.fsmeta";

static std::string R(const std::string &p);   // real path for a root-fs path

static bool s_later = false;         // changes are written a moment later, all together: /tmp alone would wear the flash
static uint32_t s_since = 0;
static void write_meta();
void settle_later(bool on) { s_later = on; if (!on) settle(true); }
void settle(bool now)
{
    std::lock_guard<std::recursive_mutex> lk(g_mmx);
    if (!s_since || (!now && (int32_t)(os::millis() - s_since) < 2000)) return;
    s_since = 0;
    write_meta();
}
void save_meta()
{
    std::lock_guard<std::recursive_mutex> lk(g_mmx);
    if (!s_later) write_meta();
    else if (g_dirty && !s_since) s_since = os::millis() | 1;
}
static void write_meta()
{
    std::lock_guard<std::recursive_mutex> lk(g_mmx);
    if (!g_dirty) return;
    std::string out;
    out.reserve(g_meta.size() * 40);
    for (auto &kv : g_meta) {
        char h[48];
        snprintf(h, sizeof h, "%o\t%d\t%d\t", kv.second.mode, kv.second.uid, kv.second.gid);
        out += h;
        out += kv.first;
        if ((kv.second.mode & T_MASK) == T_LNK) { out += '\t'; out += kv.second.link; }
        out += '\n';
    }
    std::string tmp = std::string(port::root_dir()) + META_NAME + ".new";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f) return;
    fwrite(out.data(), 1, out.size(), f);
    fclose(f);
    std::string dst = std::string(port::root_dir()) + META_NAME;
    if (::rename(tmp.c_str(), dst.c_str())) return;   // it takes the old one's place in one step
    g_dirty = false;
}

static void load_meta()
{
    std::string p = std::string(port::root_dir()) + META_NAME;
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) {
        // an interrupted save leaves only the new file
        p += ".new";
        f = fopen(p.c_str(), "rb");
        if (!f) return;
    }
    char line[600];
    while (fgets(line, sizeof line, f)) {
        size_t n = strlen(line);
        if (n && line[n - 1] == '\n') line[--n] = 0;
        char *a = line, *b = strchr(a, '\t');
        if (!b) continue;
        *b++ = 0;
        char *c = strchr(b, '\t');
        if (!c) continue;
        *c++ = 0;
        char *d = strchr(c, '\t');
        if (!d) continue;
        *d++ = 0;
        Meta m;
        m.mode = (unsigned)strtoul(a, nullptr, 8);
        m.uid = atoi(b);
        m.gid = atoi(c);
        std::string path = d;
        if ((m.mode & T_MASK) == T_LNK) {
            size_t t = path.find('\t');
            if (t == std::string::npos) continue;
            m.link = path.substr(t + 1);
            path.resize(t);
        }
        g_meta[path] = m;
    }
    fclose(f);
}

// ---------------------------------------------------------------- paths
std::string abspath(const std::string &p)
{
    std::string full = p.empty() || p[0] != '/' ? os::self()->cwd + "/" + p : p;
    std::vector<std::string> parts;
    size_t i = 0;
    while (i <= full.size()) {
        size_t j = full.find('/', i);
        if (j == std::string::npos) j = full.size();
        std::string c = full.substr(i, j - i);
        if (c.empty() || c == ".") {
        } else if (c == "..") {
            if (!parts.empty()) parts.pop_back();
        } else parts.push_back(c);
        i = j + 1;
    }
    std::string r;
    for (auto &c : parts) r += "/" + c;
    return r.empty() ? "/" : r;
}
std::string dirname(const std::string &p)
{
    size_t e = p.size();
    while (e > 1 && p[e - 1] == '/') e--;
    size_t s = p.rfind('/', e - 1);
    if (s == std::string::npos) return ".";
    if (s == 0) return "/";
    return p.substr(0, s);
}
std::string basename(const std::string &p)
{
    if (p.empty()) return "";
    size_t e = p.size();
    while (e > 1 && p[e - 1] == '/') e--;
    if (e == 1 && p[0] == '/') return "/";
    size_t s = p.rfind('/', e - 1);
    return s == std::string::npos ? p.substr(0, e) : p.substr(s + 1, e - s - 1);
}
std::string join(const std::string &a, const std::string &b)
{
    if (b.size() && b[0] == '/') return b;
    if (a.empty() || a.back() == '/') return a + b;
    return a + "/" + b;
}

static bool under(const std::string &p, const char *pre)
{
    size_t n = strlen(pre);
    return p.compare(0, n, pre) == 0 && (p.size() == n || p[n] == '/');
}

enum Where { W_ROOT, W_SD, W_VIRT, W_NONE };

static Where where(const std::string &p, std::string *real)
{
    if (procfs::is_virtual(p)) return W_VIRT;
    if (under(p, "/mnt/sd") && port::sd_dir()) {
        *real = std::string(port::sd_dir()) + p.substr(7);
        return W_SD;
    }
    if (p == META_NAME || p == std::string(META_NAME) + ".new") return W_NONE;
    *real = R(p);
    return W_ROOT;
}

static std::string R(const std::string &p) { return p == "/" ? std::string(port::root_dir()) : std::string(port::root_dir()) + p; }

std::string real_path(const std::string &path)
{
    std::string r;
    Where w = where(abspath(path), &r);
    return w == W_ROOT || w == W_SD ? r : "";
}

// ---------------------------------------------------------------- permissions
static bool in_group(os::Proc *p, int gid, bool real)
{
    if ((real ? p->gid : p->egid) == gid) return true;
    for (int g : p->groups)
        if (g == gid) return true;
    return false;
}

static bool can(const Stat &st, int need, bool real = false)
{
    os::Proc *p = os::self();
    int uid = real ? p->uid : p->euid;
    if (uid == 0) {
        if (!(need & X_OK_)) return true;
        return st.isdir() || (st.mode & 0111);
    }
    unsigned bits;
    if (uid == st.uid) bits = (st.mode >> 6) & 7;
    else if (in_group(p, st.gid, real)) bits = (st.mode >> 3) & 7;
    else bits = st.mode & 7;
    return (bits & need) == (unsigned)need;
}

// Effective attributes of a real path on the root fs (inherited from the parent when not recorded).
static void eff_meta(const std::string &p, bool isdir, Meta *m)
{
    std::lock_guard<std::recursive_mutex> lk(g_mmx);
    auto it = g_meta.find(p);
    if (it != g_meta.end()) { *m = it->second; return; }
    if (p == "/") { *m = {T_DIR | 0755, 0, 0, ""}; return; }
    Meta par;
    eff_meta(dirname(p), true, &par);
    m->uid = par.uid;
    m->gid = par.gid;
    m->mode = isdir ? (T_DIR | 0755) : (T_FILE | 0644);
    m->link.clear();
}

static void set_meta(const std::string &p, const Meta &m)
{
    std::lock_guard<std::recursive_mutex> lk(g_mmx);
    Meta def;
    g_meta.erase(p);
    eff_meta(p, (m.mode & T_MASK) == T_DIR, &def);
    if ((m.mode & T_MASK) != T_LNK && def.mode == m.mode && def.uid == m.uid && def.gid == m.gid) {
        // the default already: nothing to record
    } else g_meta[p] = m;
    g_dirty = true;
}

// Before changing a directory's owner/mode, pin its children's current attributes so they do not
// silently follow the parent.
static void pin_children(const std::string &dir)
{
    std::string real = R(dir);
    DIR *d = opendir(real.c_str());
    if (!d) return;
    std::lock_guard<std::recursive_mutex> lk(g_mmx);
    std::vector<std::pair<std::string, bool>> kids;
    while (struct dirent *e = readdir(d)) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        std::string cp = join(dir, e->d_name);
        if (cp == META_NAME) continue;
        struct stat s;
        bool isd = ::stat((real + "/" + e->d_name).c_str(), &s) == 0 && S_ISDIR(s.st_mode);
        kids.push_back({cp, isd});
    }
    closedir(d);
    for (auto &k : kids) {
        if (g_meta.count(k.first)) continue;
        Meta m;
        eff_meta(k.first, k.second, &m);
        g_meta[k.first] = m;
        g_dirty = true;
    }
    // links that live in this directory are already explicit
}

static void drop_meta_tree(const std::string &p)
{
    std::lock_guard<std::recursive_mutex> lk(g_mmx);
    std::string pre = p + "/";
    for (auto it = g_meta.begin(); it != g_meta.end();) {
        if (it->first == p || !it->first.compare(0, pre.size(), pre)) { it = g_meta.erase(it); g_dirty = true; }
        else ++it;
    }
}

static void move_meta_tree(const std::string &from, const std::string &to)
{
    std::lock_guard<std::recursive_mutex> lk(g_mmx);
    std::string pre = from + "/";
    std::vector<std::pair<std::string, Meta>> moved;
    for (auto it = g_meta.begin(); it != g_meta.end();) {
        if (it->first == from || !it->first.compare(0, pre.size(), pre)) {
            moved.push_back({to + it->first.substr(from.size()), it->second});
            it = g_meta.erase(it);
        } else ++it;
    }
    for (auto &m : moved) g_meta[m.first] = m.second;
    g_dirty = true;
}

static Meta *link_at(const std::string &p)
{
    auto it = g_meta.find(p);
    if (it != g_meta.end() && (it->second.mode & T_MASK) == T_LNK) return &it->second;
    return nullptr;
}

// ---------------------------------------------------------------- resolution
static int stat_resolved(const std::string &p, Stat *st);
// Resolve symlinks (stored ones and the kernel's) along the path. Checks search permission on every
// directory passed through. follow_last: resolve the final component too.
static int resolve(const std::string &in, bool follow_last, std::string *out, int depth = 0)
{
    if (depth > 40) return -ELOOP;
    std::string path = abspath(in);
    std::vector<std::string> comps;
    {
        size_t i = 1;
        while (i <= path.size()) {
            size_t j = path.find('/', i);
            if (j == std::string::npos) j = path.size();
            if (j > i) comps.push_back(path.substr(i, j - i));
            i = j + 1;
        }
    }
    std::string cur = "/";
    for (size_t k = 0; k < comps.size(); k++) {
        // the directory we are in must be searchable
        Stat ds;
        bool last = k + 1 == comps.size();
        std::string next = join(cur, comps[k]);
        std::string tgt;
        bool islink = false;
        if (procfs::is_virtual(next)) {
            procfs::Node n;
            if (procfs::lookup(next, &n) && n.kind == procfs::LINK) { islink = true; tgt = n.link; }
        } else {
            std::lock_guard<std::recursive_mutex> lk(g_mmx);
            Meta *m = under(next, "/mnt/sd") ? nullptr : link_at(next);
            if (m) { islink = true; tgt = m->link; }
        }
        if (os::self()->euid != 0 && !procfs::is_virtual(cur)) {
            if (stat_resolved(cur, &ds) == 0 && ds.isdir() && !can(ds, X_OK_)) return -EACCES;
        }
        if (islink && (!last || follow_last)) {
            std::string rest;
            for (size_t r = k + 1; r < comps.size(); r++) rest += "/" + comps[r];
            std::string np = tgt.size() && tgt[0] == '/' ? tgt : join(cur, tgt);
            return resolve(np + rest, follow_last, out, depth + 1);
        }
        cur = next;
    }
    *out = cur;
    return 0;
}

// lstat of an already-resolved path (no link following except none needed)
static int stat_resolved(const std::string &p, Stat *st)
{
    std::string real;
    Where w = where(p, &real);
    st->ino = std::hash<std::string>()(p) & 0xFFFFFF;
    st->link.clear();
    if (w == W_NONE) return -ENOENT;
    if (w == W_VIRT) {
        procfs::Node n;
        if (!procfs::lookup(p, &n)) return -ENOENT;
        st->uid = n.uid, st->gid = n.gid;
        st->size = n.size;
        st->mtime = time(nullptr) - (time_t)(os::millis() / 1000);
        st->nlink = n.kind == procfs::DIR ? 2 : 1;
        switch (n.kind) {
            case procfs::DIR: st->mode = T_DIR | n.perm; break;
            case procfs::LINK: st->mode = T_LNK | 0777; st->link = n.link; st->size = n.link.size(); break;
            case procfs::CHR: st->mode = T_CHR | n.perm; break;
            default: st->mode = T_FILE | n.perm; break;
        }
        return 0;
    }
    if (w == W_ROOT) {
        std::lock_guard<std::recursive_mutex> lk(g_mmx);
        Meta *m = link_at(p);
        if (m) {
            st->mode = m->mode, st->uid = m->uid, st->gid = m->gid;
            st->link = m->link;
            st->size = m->link.size();
            st->mtime = 0;
            struct stat s;
            std::string lr = R(p);
            if (::stat(lr.c_str(), &s) == 0) st->mtime = s.st_mtime;
            return 0;
        }
    }
    struct stat s;
    if (::stat(real.c_str(), &s) != 0) {
        // /mnt/sd without a card is still an (empty) directory on the root fs
        return -errno;
    }
    bool isd = S_ISDIR(s.st_mode);
    st->size = isd ? 4096 : (uint64_t)s.st_size;
    st->mtime = s.st_mtime;
    st->nlink = isd ? 2 : 1;
    if (w == W_SD) {
        st->uid = 1000, st->gid = 1000;
        st->mode = isd ? (T_DIR | 0755) : (T_FILE | 0644);
        return 0;
    }
    Meta m;
    eff_meta(p, isd, &m);
    st->uid = m.uid, st->gid = m.gid;
    st->mode = (isd ? T_DIR : T_FILE) | (m.mode & 07777);
    return 0;
}

int lstat(const std::string &path, Stat *st)
{
    std::string ap = abspath(path);
    if (ap == "/") return stat_resolved(ap, st);
    std::string dir;
    int e = resolve(dirname(ap), true, &dir);
    if (e) return e;
    return stat_resolved(join(dir, basename(ap)), st);
}

int stat(const std::string &path, Stat *st)
{
    std::string p;
    int e = resolve(path, true, &p);
    if (e) return e;
    return stat_resolved(p, st);
}

int realpath(const std::string &path, std::string *out)
{
    std::string p;
    int e = resolve(path, true, &p);
    if (e) return e;
    Stat st;
    e = stat_resolved(p, &st);
    if (e) return e;
    *out = p;
    return 0;
}

bool exists(const std::string &path)
{
    Stat st;
    return stat(path, &st) == 0;
}
bool isdir(const std::string &path)
{
    Stat st;
    return stat(path, &st) == 0 && st.isdir();
}

int access(const std::string &path, int mode)
{
    Stat st;
    int e = stat(path, &st);
    if (e) return e;
    if (mode == 0) return 0;
    if (mode & W_OK_) {
        std::string p;
        procfs::Node n;
        if (resolve(path, true, &p) == 0 && procfs::is_virtual(p) && procfs::lookup(p, &n) && n.kind == procfs::FILE && !n.write)
            return -EACCES;
    }
    return can(st, mode, true) ? 0 : -EACCES;
}

// parent dir writable + searchable
static int check_parent(const std::string &p, std::string *dirp)
{
    std::string dir;
    int e = resolve(dirname(p), true, &dir);
    if (e) return e;
    Stat ds;
    e = stat_resolved(dir, &ds);
    if (e) return e;
    if (!ds.isdir()) return -ENOTDIR;
    if (procfs::is_virtual(dir)) return -EACCES;
    if (!can(ds, W_OK_ | X_OK_)) return -EACCES;
    if (dirp) *dirp = dir;
    return 0;
}

// sticky directories: only the owner of the file, of the dir, or root may remove/rename
static bool sticky_ok(const std::string &dir, const Stat &victim)
{
    Stat ds;
    if (stat_resolved(dir, &ds)) return true;
    if (!(ds.mode & 01000)) return true;
    int u = os::self()->euid;
    return u == 0 || u == victim.uid || u == ds.uid;
}

// ---------------------------------------------------------------- real files
struct RealFile : os::File {
    int fd;
    explicit RealFile(int f) : fd(f) {}
    ~RealFile() override { ::close(fd); }
    long read(void *b, size_t n) override
    {
        long k = ::read(fd, b, n);
        return k < 0 ? -errno : k;
    }
    long write(const void *b, size_t n) override
    {
        if (oflags & os::APPEND) ::lseek(fd, 0, SEEK_END);
        long k = ::write(fd, b, n);
        return k < 0 ? -errno : k;
    }
    long seek(long off, int whence) override
    {
        long k = ::lseek(fd, off, whence);
        return k < 0 ? -errno : k;
    }
    int sync() override { return ::fsync(fd) ? -errno : 0; }
};

// /dev/fd/N, /proc/self/fd/N and /dev/std*: the process's own descriptors, duplicated (like Linux).
static bool own_fd(const std::string &ap, int *fd)
{
    std::string me = "/proc/" + std::to_string(os::self()->pid) + "/fd/";
    const char *pre[] = {"/dev/fd/", "/proc/self/fd/", me.c_str()};
    for (const char *p : pre) {
        size_t n = strlen(p);
        if (!ap.compare(0, n, p) && ap.size() > n && ap.find_first_not_of("0123456789", n) == std::string::npos) {
            *fd = atoi(ap.c_str() + n);
            return true;
        }
    }
    if (ap == "/dev/stdin") { *fd = 0; return true; }
    if (ap == "/dev/stdout") { *fd = 1; return true; }
    if (ap == "/dev/stderr") { *fd = 2; return true; }
    return false;
}

int open(const std::string &path, int flags, os::FileP *out, unsigned mode)
{
    std::string ap = abspath(path);
    int ownfd;
    if (own_fd(ap, &ownfd)) {
        os::FileP f = os::get(ownfd);
        if (!f) return -EBADF;
        if (ownfd == 1 || ownfd == 2) os::flush(ownfd);
        *out = f;
        return 0;
    }
    std::string p;
    int e = resolve(ap, !(flags & os::NOFOLLOW), &p);
    if (e) return e;
    Stat st;
    int se = stat_resolved(p, &st);
    if (se == 0 && (flags & os::CREAT) && (flags & os::EXCL)) return -EEXIST;
    if (se == 0 && st.islnk()) {
        // a dangling link: create its target
        return -ELOOP;
    }
    bool wr = flags & os::WR;
    if (se == 0) {
        if (st.isdir() && wr) return -EISDIR;
        if ((flags & os::RD) && !can(st, R_OK_)) return -EACCES;
        if (wr && !can(st, W_OK_)) return -EACCES;
    } else if (se == -ENOENT && (flags & os::CREAT)) {
        std::string dir;
        e = check_parent(p, &dir);
        if (e) return e;
        if (p.size() > 1 && p.back() == '/') return -EISDIR;
    } else return se;

    std::string real;
    Where w = where(p, &real);
    if (w == W_VIRT) {
        procfs::Node n;
        if (!procfs::lookup(p, &n)) return -ENOENT;
        if (n.kind == procfs::DIR) {
            if (wr) return -EISDIR;
            auto mf = std::make_shared<os::MemFile>();
            mf->path = ap;
            mf->oflags = flags;
            *out = mf;
            return 0;
        }
        if (n.kind == procfs::CHR || n.open) {
            os::FileP f = n.open ? n.open(flags) : nullptr;
            if (!f) return -ENXIO;
            *out = f;
            return 0;
        }
        if (wr && !n.write) return -EACCES;
        auto mf = std::make_shared<os::MemFile>();
        mf->path = ap;
        mf->oflags = flags;
        if (!(flags & os::TRUNC) && n.read) mf->data = n.read();
        if (flags & os::TRUNC) mf->data.clear();
        if (wr) {
            mf->writable = true;
            auto wfn = n.write;
            mf->on_close = [wfn](const std::string &d) { return wfn(d); };
            if (!(flags & os::APPEND)) { mf->data.clear(); }
        }
        *out = mf;
        return 0;
    }
    if (w == W_NONE) return -ENOENT;
    int of = (flags & os::RDWR) == os::RDWR ? O_RDWR : wr ? O_WRONLY : O_RDONLY;
    if (flags & os::CREAT) of |= O_CREAT;
    if (flags & os::TRUNC) of |= O_TRUNC;
    if (flags & os::APPEND) of |= O_APPEND;
    if (se == 0 && st.isdir()) {
        auto mf = std::make_shared<os::MemFile>();
        mf->path = ap;
        *out = mf;
        return 0;
    }
    int fd = ::open(real.c_str(), of, 0666);
    if (fd < 0) return -errno;
    if (se != 0 && w == W_ROOT) {
        os::Proc *pr = os::self();
        Meta par;
        eff_meta(dirname(p), true, &par);
        Meta m = {T_FILE | ((mode & 07777) & ~pr->umask), pr->euid, (par.mode & 02000) ? par.gid : pr->egid, ""};
        set_meta(p, m);
        save_meta();
    }
    auto rf = std::make_shared<RealFile>(fd);
    rf->path = ap;
    rf->oflags = flags;
    *out = rf;
    return 0;
}

int list(const std::string &dir, std::vector<std::string> &names)
{
    std::string p;
    int e = resolve(dir, true, &p);
    if (e) return e;
    Stat st;
    e = stat_resolved(p, &st);
    if (e) return e;
    if (!st.isdir()) return -ENOTDIR;
    if (!can(st, R_OK_)) return -EACCES;
    names.clear();
    std::string real;
    Where w = where(p, &real);
    if (w == W_VIRT) {
        procfs::Node n;
        if (procfs::lookup(p, &n)) names = n.children;
    } else {
        DIR *d = opendir(real.c_str());
        if (d) {
            while (struct dirent *de = readdir(d)) {
                if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, "..")) continue;
                if (p == "/" && (!strcmp(de->d_name, META_NAME + 1) || !strncmp(de->d_name, ".fsmeta", 7))) continue;
                names.push_back(de->d_name);
            }
            closedir(d);
        }
        if (w == W_ROOT) {
            // symbolic links live only in the metadata
            std::lock_guard<std::recursive_mutex> lk(g_mmx);
            std::string pre = p == "/" ? "/" : p + "/";
            for (auto &kv : g_meta) {
                if ((kv.second.mode & T_MASK) != T_LNK) continue;
                if (kv.first.compare(0, pre.size(), pre)) continue;
                std::string rest = kv.first.substr(pre.size());
                if (rest.empty() || rest.find('/') != std::string::npos) continue;
                names.push_back(rest);
            }
        }
        procfs::inject(p, names);
    }
    std::sort(names.begin(), names.end());
    names.erase(std::unique(names.begin(), names.end()), names.end());
    return 0;
}

int mkdir(const std::string &path, unsigned mode)
{
    std::string ap = abspath(path);
    Stat st;
    if (lstat(ap, &st) == 0) return -EEXIST;
    std::string dir;
    int e = check_parent(ap, &dir);
    if (e) return e;
    std::string p = join(dir, basename(ap));
    std::string real;
    Where w = where(p, &real);
    if (w != W_ROOT && w != W_SD) return -EACCES;
    if (::mkdir(real.c_str(), 0777) != 0) return -errno;
    if (w == W_ROOT) {
        os::Proc *pr = os::self();
        Meta par;
        eff_meta(dir, true, &par);
        unsigned m = (mode & 07777) & ~pr->umask;
        if (par.mode & 02000) m |= 02000;
        set_meta(p, {T_DIR | m, pr->euid, (par.mode & 02000) ? par.gid : pr->egid, ""});
        save_meta();
    }
    return 0;
}

int rmdir(const std::string &path)
{
    std::string ap = abspath(path);
    if (ap == "/") return -EBUSY;
    std::string dir;
    int e = check_parent(ap, &dir);
    if (e) return e;
    std::string p = join(dir, basename(ap));
    Stat st;
    e = stat_resolved(p, &st);
    if (e) return e;
    if (!st.isdir()) return -ENOTDIR;
    if (!sticky_ok(dir, st)) return -EPERM;
    std::vector<std::string> kids;
    list(p, kids);
    if (!kids.empty()) return -ENOTEMPTY;
    std::string real;
    Where w = where(p, &real);
    if (w != W_ROOT && w != W_SD) return -EBUSY;
    if (p == "/mnt/sd" && port::sd_dir()) return -EBUSY;
    if (::rmdir(real.c_str()) != 0) return -errno;
    if (w == W_ROOT) { drop_meta_tree(p); save_meta(); }
    return 0;
}

int unlink(const std::string &path)
{
    std::string ap = abspath(path);
    std::string dir;
    int e = check_parent(ap, &dir);
    if (e) return e;
    std::string p = join(dir, basename(ap));
    Stat st;
    e = stat_resolved(p, &st);
    if (e) return e;
    if (st.isdir()) return -EISDIR;
    if (!sticky_ok(dir, st)) return -EPERM;
    std::string real;
    Where w = where(p, &real);
    if (w == W_ROOT && st.islnk()) {
        std::lock_guard<std::recursive_mutex> lk(g_mmx);
        g_meta.erase(p);
        g_dirty = true;
        save_meta();
        return 0;
    }
    if (w != W_ROOT && w != W_SD) return -EACCES;
    if (::unlink(real.c_str()) != 0) return -errno;
    if (w == W_ROOT) {
        std::lock_guard<std::recursive_mutex> lk(g_mmx);
        if (g_meta.erase(p)) { g_dirty = true; save_meta(); }
    }
    return 0;
}

int rename(const std::string &from, const std::string &to)
{
    std::string af = abspath(from), at = abspath(to);
    std::string fd, td;
    int e = check_parent(af, &fd);
    if (e) return e;
    e = check_parent(at, &td);
    if (e) return e;
    std::string pf = join(fd, basename(af)), pt = join(td, basename(at));
    Stat sf, stt;
    e = stat_resolved(pf, &sf);
    if (e) return e;
    if (!sticky_ok(fd, sf)) return -EPERM;
    bool texists = stat_resolved(pt, &stt) == 0;
    if (texists && !sticky_ok(td, stt)) return -EPERM;
    if (pt == pf) return 0;
    if (sf.isdir() && (pt.compare(0, pf.size() + 1, pf + "/") == 0)) return -EINVAL;
    if (texists) {
        if (stt.isdir() && !sf.isdir()) return -EISDIR;
        if (!stt.isdir() && sf.isdir()) return -ENOTDIR;
    }
    std::string rf, rt;
    Where wf = where(pf, &rf), wt = where(pt, &rt);
    if (wf != wt || (wf != W_ROOT && wf != W_SD)) return -EXDEV;
    if (wf == W_ROOT && sf.islnk()) {
        std::lock_guard<std::recursive_mutex> lk(g_mmx);
        Meta m = g_meta[pf];
        g_meta.erase(pf);
        if (texists && !stt.isdir()) ::unlink(rt.c_str());
        g_meta[pt] = m;
        g_dirty = true;
        save_meta();
        return 0;
    }
    if (texists) {
        if (stt.isdir()) {
            std::vector<std::string> k;
            list(pt, k);
            if (!k.empty()) return -ENOTEMPTY;
            ::rmdir(rt.c_str());
        } else if (stt.islnk()) {
            std::lock_guard<std::recursive_mutex> lk(g_mmx);
            g_meta.erase(pt);
        } else ::unlink(rt.c_str());
    }
    if (wf == W_ROOT) {
        // keep the attributes it has now, wherever it goes
        std::lock_guard<std::recursive_mutex> lk(g_mmx);
        if (!g_meta.count(pf)) {
            Meta m;
            eff_meta(pf, sf.isdir(), &m);
            g_meta[pf] = m;
        }
        if (sf.isdir()) pin_children(pf);
    }
    if (::rename(rf.c_str(), rt.c_str()) != 0) return -errno;
    if (wf == W_ROOT) {
        drop_meta_tree(pt);
        move_meta_tree(pf, pt);
        std::lock_guard<std::recursive_mutex> lk(g_mmx);
        Meta m = g_meta[pt];
        set_meta(pt, m);
        save_meta();
    }
    return 0;
}

static int owner_op(const std::string &path, bool follow, std::string *p, Stat *st)
{
    int e = resolve(path, follow, p);
    if (e) return e;
    e = stat_resolved(*p, st);
    if (e) return e;
    std::string real;
    Where w = where(*p, &real);
    if (w == W_VIRT) return -EPERM;
    if (w == W_SD) return -EPERM;   // vfat has no owners or modes
    return 0;
}

int chmod(const std::string &path, unsigned mode)
{
    std::string p;
    Stat st;
    int e = owner_op(path, true, &p, &st);
    if (e) return e;
    os::Proc *pr = os::self();
    if (pr->euid != 0 && pr->euid != st.uid) return -EPERM;
    if (pr->euid != 0 && !in_group(pr, st.gid, false)) mode &= ~02000;
    std::lock_guard<std::recursive_mutex> lk(g_mmx);
    if (st.isdir()) pin_children(p);
    set_meta(p, {(st.mode & T_MASK) | (mode & 07777), st.uid, st.gid, ""});
    save_meta();
    return 0;
}

int chown(const std::string &path, int uid, int gid)
{
    std::string p;
    Stat st;
    int e = owner_op(path, true, &p, &st);
    if (e) return e;
    os::Proc *pr = os::self();
    if (pr->euid != 0) {
        if (uid != -1 && uid != st.uid) return -EPERM;
        if (pr->euid != st.uid) return -EPERM;
        if (gid != -1 && !in_group(pr, gid, false)) return -EPERM;
    }
    unsigned mode = st.mode & 07777;
    if (pr->euid != 0 || uid != -1) mode &= ~06000 | (st.isdir() ? 02000 : 0);   // chown clears setuid/setgid on files
    std::lock_guard<std::recursive_mutex> lk(g_mmx);
    if (st.isdir()) pin_children(p);
    set_meta(p, {(st.mode & T_MASK) | mode, uid == -1 ? st.uid : uid, gid == -1 ? st.gid : gid, ""});
    save_meta();
    return 0;
}

int symlink(const std::string &target, const std::string &linkpath)
{
    std::string ap = abspath(linkpath);
    Stat st;
    if (lstat(ap, &st) == 0) return -EEXIST;
    std::string dir;
    int e = check_parent(ap, &dir);
    if (e) return e;
    std::string p = join(dir, basename(ap));
    std::string real;
    if (where(p, &real) != W_ROOT) return -EPERM;
    os::Proc *pr = os::self();
    std::lock_guard<std::recursive_mutex> lk(g_mmx);
    g_meta[p] = {T_LNK | 0777, pr->euid, pr->egid, target};
    g_dirty = true;
    save_meta();
    return 0;
}

int readlink(const std::string &path, std::string *target)
{
    Stat st;
    int e = lstat(path, &st);
    if (e) return e;
    if (!st.islnk()) return -EINVAL;
    *target = st.link;
    return 0;
}

int utime(const std::string &path, time_t t)
{
    std::string p;
    int e = resolve(path, true, &p);
    if (e) return e;
    Stat st;
    e = stat_resolved(p, &st);
    if (e) return e;
    os::Proc *pr = os::self();
    if (pr->euid != 0 && pr->euid != st.uid && !can(st, W_OK_)) return -EACCES;
    std::string real;
    Where w = where(p, &real);
    if (w == W_VIRT) return 0;
    struct utimbuf ub = {t, t};
    if (::utime(real.c_str(), &ub) != 0) {
        // some flash filesystems keep no times: rewriting nothing still counts
        return 0;
    }
    return 0;
}

int truncate(const std::string &path, uint64_t size)
{
    os::FileP f;
    int e = open(path, os::WR, &f);
    if (e) return e;
    std::string real = real_path(path);
    f.reset();
    if (real.empty()) return 0;
    return ::truncate(real.c_str(), (off_t)size) ? -errno : 0;
}

int chdir(const std::string &path)
{
    std::string p;
    int e = resolve(path, true, &p);
    if (e) return e;
    Stat st;
    e = stat_resolved(p, &st);
    if (e) return e;
    if (!st.isdir()) return -ENOTDIR;
    if (!can(st, X_OK_)) return -EACCES;
    // like the shell, keep the logical path (through symlinks)
    const std::string to = abspath(path);
    os::proc_lock();
    os::self()->cwd = to;
    os::proc_unlock();
    return 0;
}

int read_file(const std::string &path, std::string *data, size_t limit)
{
    os::FileP f;
    int e = open(path, os::RD, &f);
    if (e) return e;
    Stat st;
    if (stat(path, &st) == 0 && st.isdir()) return -EISDIR;
    data->clear();
    char b[512];
    for (;;) {
        long k = f->read(b, sizeof b);
        if (k < 0) return (int)k;
        if (k == 0) break;
        data->append(b, k);
        if (data->size() > limit) return -EFBIG;
    }
    return 0;
}

int write_file(const std::string &path, const std::string &data, bool append, unsigned mode)
{
    os::FileP f;
    int e = open(path, os::WR | os::CREAT | (append ? os::APPEND : os::TRUNC), &f, mode);
    if (e) return e;
    size_t done = 0;
    while (done < data.size()) {
        long k = f->write(data.data() + done, data.size() - done);
        if (k <= 0) return k ? (int)k : -EIO;
        done += k;
    }
    return 0;
}

std::vector<Mount> mounts()
{
    std::vector<Mount> v;
    port::FsInfo fi;
    port::fs_info(port::root_dir(), &fi);
    v.push_back({fi.dev[0] ? fi.dev : "/dev/root", "/", fi.type[0] ? fi.type : "littlefs", "rw,relatime", port::root_dir()});
    v.push_back({"devtmpfs", "/dev", "devtmpfs", "rw,nosuid", ""});
    v.push_back({"proc", "/proc", "proc", "rw,nosuid,nodev,noexec", ""});
    v.push_back({"sysfs", "/sys", "sysfs", "rw,nosuid,nodev,noexec", ""});
    if (port::sd_dir()) {
        port::FsInfo s;
        port::fs_info(port::sd_dir(), &s);
        v.push_back({s.dev[0] ? s.dev : "/dev/mmcblk0p1", "/mnt/sd", s.type[0] ? s.type : "vfat", "rw,uid=1000,gid=1000,fmask=0133,dmask=0022", port::sd_dir()});
    }
    return v;
}

int mount_sd()
{
    if (port::sd_dir()) return -EBUSY;
    mkdir("/mnt", 0755);
    ::mkdir(R("/mnt/sd").c_str(), 0777);
    return port::sd_mount() ? 0 : -ENODEV;
}
int umount_sd()
{
    if (!port::sd_dir()) return -EINVAL;
    // busy if any process has its cwd there
    os::proc_lock();
    bool busy = false;
    for (int pid : os::pids()) {
        os::Proc *p = os::find(pid);
        if (p && under(p->cwd, "/mnt/sd")) busy = true;
    }
    os::proc_unlock();
    if (busy) return -EBUSY;
    return port::sd_unmount() ? 0 : -EIO;
}

std::string type_char(unsigned mode)
{
    switch (mode & T_MASK) {
        case T_DIR: return "d";
        case T_LNK: return "l";
        case T_CHR: return "c";
        case T_FIFO: return "p";
        default: return "-";
    }
}

std::string mode_string(unsigned m)
{
    std::string s = type_char(m);
    const char *rwx = "rwxrwxrwx";
    for (int i = 0; i < 9; i++) s += (m & (0400 >> i)) ? rwx[i] : '-';
    if (m & 04000) s[3] = (m & 0100) ? 's' : 'S';
    if (m & 02000) s[6] = (m & 0010) ? 's' : 'S';
    if (m & 01000) s[9] = (m & 0001) ? 't' : 'T';
    return s;
}

bool is_cmd_path(const std::string &path, std::string *cmd)
{
    std::string p;
    if (resolve(path, false, &p)) return false;   // the applet links themselves point at tandem
    if (p.compare(0, 9, "/usr/bin/") || p.find('/', 9) != std::string::npos) return false;
    std::string n = p.substr(9);
    if (!os::find_cmd(n.c_str())) return false;
    *cmd = n;
    return true;
}

// ---------------------------------------------------------------- first boot
static void ensure_dir(const std::string &p, unsigned mode, int uid, int gid)
{
    std::string real = R(p);
    struct stat s;
    if (::stat(real.c_str(), &s) != 0) ::mkdir(real.c_str(), 0777);
    std::lock_guard<std::recursive_mutex> lk(g_mmx);
    if (!g_meta.count(p) || p == "/tmp") set_meta(p, {T_DIR | mode, uid, gid, ""});
}

void init()
{
    load_meta();
    // the base tree; files in /etc are written by the users module on first boot
    ensure_dir("/etc", 0755, 0, 0);
    ensure_dir("/home", 0755, 0, 0);
    ensure_dir("/root", 0700, 0, 0);
    ensure_dir("/tmp", 01777, 0, 0);
    ensure_dir("/var", 0755, 0, 0);
    ensure_dir("/var/log", 0755, 0, 0);
    ensure_dir("/var/tmp", 01777, 0, 0);
    ensure_dir("/usr", 0755, 0, 0);
    ensure_dir("/usr/local", 0755, 0, 0);
    ensure_dir("/usr/local/bin", 0755, 0, 0);
    ensure_dir("/usr/share", 0755, 0, 0);
    ensure_dir("/opt", 0755, 0, 0);
    ensure_dir("/mnt", 0755, 0, 0);
    ensure_dir("/mnt/sd", 0755, 1000, 1000);
    ensure_dir("/srv", 0755, 0, 0);
    // /tmp is emptied at every boot, like a tmpfs
    std::string rt = R("/tmp");
    std::function<void(const std::string &)> wipe = [&](const std::string &d) {
        DIR *dd = opendir(d.c_str());
        if (!dd) return;
        std::vector<std::string> kids;
        while (struct dirent *e = readdir(dd))
            if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) kids.push_back(e->d_name);
        closedir(dd);
        for (auto &k : kids) {
            std::string c = d + "/" + k;
            struct stat s;
            if (::stat(c.c_str(), &s) == 0 && S_ISDIR(s.st_mode)) { wipe(c); ::rmdir(c.c_str()); }
            else ::unlink(c.c_str());
        }
    };
    wipe(rt);
    {
        std::lock_guard<std::recursive_mutex> lk(g_mmx);
        std::string pre = "/tmp/";
        for (auto it = g_meta.begin(); it != g_meta.end();) {
            if (!it->first.compare(0, pre.size(), pre)) { it = g_meta.erase(it); g_dirty = true; }
            else ++it;
        }
    }
    save_meta();
}

}  // namespace vfs
