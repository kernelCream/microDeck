// /sd: the card in Core 1, as files here (os/kernel/card.h does the work).
#include "board.h"
#include "card.h"
#include "esp_vfs.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <utime.h>

namespace {
int ret(long r) { if (r < 0) { errno = (int)-r; return -1; } return (int)r; }
int f_open(const char *p, int fl, int)
{
    const int acc = fl & O_ACCMODE;
    int f = acc == O_RDONLY ? card::RD : acc == O_WRONLY ? card::WR : card::RD | card::WR;
    if (fl & O_CREAT) f |= card::CREAT;
    if (fl & O_TRUNC) f |= card::TRUNC;
    if (fl & O_EXCL) f |= card::EXCL;
    if (fl & O_APPEND) f |= card::APPEND;
    return ret(card::open(p, f));
}
ssize_t f_read(int fd, void *b, size_t n) { return ret(card::read(fd, b, n)); }
ssize_t f_write(int fd, const void *b, size_t n) { return ret(card::write(fd, b, n)); }
off_t f_seek(int fd, off_t o, int w) { return ret(card::seek(fd, (long)o, w)); }
int f_close(int fd) { return ret(card::close(fd)); }
int f_sync(int fd) { return ret(card::sync(fd)); }
void put(const card::Stat &s, struct stat *st)
{
    memset(st, 0, sizeof *st);
    st->st_mode = (s.dir ? S_IFDIR : S_IFREG) | 0777;
    st->st_size = (off_t)s.size, st->st_mtime = st->st_atime = st->st_ctime = (time_t)s.mtime;
}
int f_fstat(int fd, struct stat *st) { card::Stat s; const int r = card::fstat(fd, &s); if (!r) put(s, st); return ret(r); }
int f_stat(const char *p, struct stat *st) { card::Stat s; const int r = card::stat(p, &s); if (!r) put(s, st); return ret(r); }
int f_unlink(const char *p) { return ret(card::unlink(p)); }
int f_rename(const char *a, const char *b) { return ret(card::rename(a, b)); }
int f_mkdir(const char *p, mode_t) { return ret(card::mkdir(p)); }
int f_rmdir(const char *p) { return ret(card::rmdir(p)); }
int f_truncate(const char *p, off_t n) { return ret(card::truncate(p, (uint32_t)n)); }
int f_ftruncate(int fd, off_t n) { return ret(card::ftruncate(fd, (uint32_t)n)); }
int f_utime(const char *p, const struct utimbuf *t) { return ret(card::utime(p, (uint32_t)(t ? t->modtime : time(nullptr)))); }

struct Dir { DIR d; std::vector<card::Entry> v; size_t at = 0; struct dirent e; };   // (d first: it's what the caller holds)
DIR *f_opendir(const char *p)
{
    auto *d = new Dir();
    const int r = card::list(p, &d->v);
    if (r < 0) { delete d; errno = -r; return nullptr; }
    return &d->d;
}
struct dirent *f_readdir(DIR *p)
{
    Dir *d = (Dir *)p;
    if (d->at >= d->v.size()) return nullptr;
    const card::Entry &e = d->v[d->at++];
    d->e.d_ino = 0, d->e.d_type = e.st.dir ? DT_DIR : DT_REG;
    strlcpy(d->e.d_name, e.name.c_str(), sizeof d->e.d_name);
    return &d->e;
}
int f_closedir(DIR *p) { delete (Dir *)p; return 0; }
}

namespace sdvfs {
void init()
{
    esp_vfs_t v = {};
    v.flags = ESP_VFS_FLAG_DEFAULT;
    v.open = f_open, v.read = f_read, v.write = f_write, v.lseek = f_seek, v.close = f_close, v.fsync = f_sync, v.fstat = f_fstat;
    v.stat = f_stat, v.unlink = f_unlink, v.rename = f_rename, v.mkdir = f_mkdir, v.rmdir = f_rmdir, v.truncate = f_truncate, v.ftruncate = f_ftruncate;
    v.utime = f_utime, v.opendir = f_opendir, v.readdir = f_readdir, v.closedir = f_closedir;
    ESP_ERROR_CHECK(esp_vfs_register("/sd", &v, nullptr));
}
}
