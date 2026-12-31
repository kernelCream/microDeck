#include "io_service.h"
#include "fractal.h"
#include <dirent.h>
#include <algorithm>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <utime.h>

using namespace bus;

IoService::IoService(Board *b) : b_(b), in_(rxbuf_) {}

void IoService::send(uint8_t type, const void *p, size_t n, const void *p2, size_t n2)
{
    if (n + n2 > MAXP) return;
    std::lock_guard<std::mutex> lk(tx_);
    if (n) memcpy(txbuf_ + 6, p, n);
    if (n2) memcpy(txbuf_ + 6 + n, p2, n2);
    b_->send(txbuf_, seal(txbuf_, type, seq_++, n + n2));
}

void IoService::feed(const uint8_t *p, size_t n)
{
    in_.feed(p, n, [this](uint8_t t, uint8_t, const uint8_t *d, size_t l) { frame(t, d, l); });
}

void IoService::idle() { in_.idle([this](uint8_t t, uint8_t, const uint8_t *d, size_t l) { frame(t, d, l); }); }

void IoService::frame(uint8_t type, const uint8_t *p, size_t n)
{
    heard_ = b_->ms();
    online_ = true;
    auto u16 = [&](size_t i) { return (uint16_t)(p[i] | p[i + 1] << 8); };
    auto u32 = [&](size_t i) { return (uint32_t)(p[i] | p[i + 1] << 8 | p[i + 2] << 16 | (uint32_t)p[i + 3] << 24); };
    switch (type) {
        case T_REQ: {
            if (n < 3) return;
            const uint16_t id = u16(0);
            if (!have_rep_ || id != rep_id_) {   // asked again: the same answer, not the same work
                rep_.clear();
                rep_res_ = request(p[2], p + 3, n - 3);
                rep_id_ = id, have_rep_ = true;
            }
            uint8_t h[6] = {(uint8_t)id, (uint8_t)(id >> 8), (uint8_t)rep_res_, (uint8_t)(rep_res_ >> 8), (uint8_t)(rep_res_ >> 16), (uint8_t)(rep_res_ >> 24)};
            send(T_REP, h, 6, rep_.data(), rep_.size());
            break;
        }
        case T_BLIT: {
            if (n < 3) return;
            bool good = false;
            b_->draw(p + 1, n - 1, &good);
            const uint8_t a[2] = {p[0], good};
            send(T_BLIT_OK, a, 2);
            break;
        }
        case T_LIGHT: if (n >= 4) b_->panel_rate(p[1], u16(2)); if (n) b_->light(p[0]); break;
        case T_VOLUME: if (n) b_->volume(p[0]); break;
        case T_TONE: if (n >= 4) b_->tone(u16(0), u16(2)); break;
        case T_PCM: {
            if (!pcm_ || n < 6) return;
            uint32_t pos = u32(0);
            const int32_t skip = (int32_t)(pcm_pos_ - pos), have = (int32_t)(n - 4) / 2;
            if (skip < 0) {   // some were lost: silence keeps the place
                static const int16_t Z[64] = {};
                for (int32_t k = -skip; k > 0; k -= 64) b_->pcm(Z, (size_t)(k > 64 ? 64 : k));
                pcm_pos_ = pos;
            } else if (skip >= have) return;
            const int32_t from = skip > 0 ? skip : 0;
            int16_t s[128];
            for (int32_t i = from; i < have; i += 128) {
                const int32_t k = have - i > 128 ? 128 : have - i;
                memcpy(s, p + 4 + i * 2, (size_t)k * 2);
                b_->pcm(s, (size_t)k);
            }
            pcm_pos_ += (uint32_t)(have - from);
            break;
        }
        case T_SENSE: if (n) b_->sense(p[0]); break;
        case T_MON: if (n >= 4) b_->monitor(p[0], p[1], u16(2)); break;
        case T_GROOVE: if (n) b_->groove_in(p[0], p + 1, n - 1); break;
        default: break;
    }
}

void IoService::send_keys()
{
    uint8_t m[17];
    memcpy(m, &held_, 8);
    m[8] = count_;
    memcpy(m + 9, hist_, 8);
    send(T_KEYS, m, 17);
    keys_at_ = b_->ms();
}

void IoService::keys(uint64_t held)
{
    if (held == held_) return;
    for (int i = 0; i < 61; i++)
        if ((held ^ held_) >> i & 1) {
            memmove(hist_, hist_ + 1, 7);
            hist_[7] = (uint8_t)(i | (held >> i & 1 ? 0x80 : 0));
            count_++;
        }
    held_ = held;
    send_keys();
}

void IoService::poll()
{
    const uint32_t t = b_->ms();
    if (online_ && !within(t, heard_, 3000)) { online_ = false; b_->sense(0); b_->monitor(false, 0, 0); if (pcm_) { b_->pcm_close(false); pcm_ = false; } b_->groove(false); }
    if (t - status_at_ >= 1000) {
        status_at_ = t;
        Status s = {};
        s.version = VERSION;
        s.bad = in_.bad;
        b_->status(&s);
        s.flags = (uint8_t)(s.flags | (pcm_ ? F_PCM : 0) | (b_->card() ? F_CARD : 0));
        send(T_STATUS, &s, sizeof s);
    }
    if (t - keys_at_ >= (held_ ? 60u : 500u)) send_keys();   // a lost frame doesn't lose a key
    if (pcm_ && t - pcm_at_ >= 20) {
        pcm_at_ = t;
        const uint32_t a[2] = {b_->pcm_played(), b_->pcm_room()};
        send(T_PCM_AT, a, 8);
    }
}

// ---------------------------------------------------------------- requests
std::string IoService::path(const uint8_t *p, size_t n)
{
    const char *root = b_->card();
    std::string s(root ? root : "");
    const std::string rel((const char *)p, strnlen((const char *)p, n));
    if (rel.empty() || rel[0] != '/') s += '/';
    return s + rel;
}
IoService::File *IoService::file(int h)
{
    const int i = h & 15;
    return i < FILES && f_[i].fd >= 0 && f_[i].gen == (h >> 4 & 0xFF) ? &f_[i] : nullptr;
}
void IoService::card_gone() { for (auto &f : f_) if (f.fd >= 0) { ::close(f.fd); f.fd = -1; } }

static void put(std::string &s, const void *p, size_t n) { s.append((const char *)p, n); }
static FStat fstat_of(const struct stat &st) { return {(uint32_t)st.st_size, (uint32_t)st.st_mtime, (uint8_t)S_ISDIR(st.st_mode)}; }

int32_t IoService::request(uint8_t op, const uint8_t *p, size_t n)
{
    auto u32 = [&](size_t i) { return i + 4 <= n ? (uint32_t)(p[i] | p[i + 1] << 8 | p[i + 2] << 16 | (uint32_t)p[i + 3] << 24) : 0u; };
    auto fail = [] { return errno ? -errno : -EIO; };
    errno = 0;
    if (op >= OP_STATFS && op <= OP_UTIME && !b_->card()) return -ENODEV;
    switch (op) {
        case OP_HELLO: {
            // a new Core 2, or one that restarted: nothing of the old one's stays open
            card_gone();
            if (pcm_) { b_->pcm_close(false); pcm_ = false; }
            b_->sense(0), b_->monitor(false, 0, 0), b_->groove(false);
            rep_ = std::string(1, (char)VERSION);
            return b_->card() ? 1 : 0;
        }
        case OP_MOUNT: return b_->mount();
        case OP_UMOUNT: card_gone(); return b_->umount();
        case OP_STATFS: {
            uint64_t v[2] = {};
            const int r = b_->statfs(&v[0], &v[1]);
            put(rep_, v, sizeof v);
            return r;
        }
        case OP_OPEN: {
            if (n < 5) return -EINVAL;
            const uint32_t fl = u32(0);   // 1 read, 2 write, 4 create, 8 truncate, 16 exclusive
            int i = 0;
            while (i < FILES && f_[i].fd >= 0) i++;
            if (i == FILES) return -EMFILE;
            int of = (fl & 3) == 3 ? O_RDWR : fl & 2 ? O_WRONLY : O_RDONLY;
            if (fl & 4) of |= O_CREAT;
            if (fl & 8) of |= O_TRUNC;
            if (fl & 16) of |= O_EXCL;
            const int fd = ::open(path(p + 4, n - 4).c_str(), of, 0666);
            if (fd < 0) return fail();
            f_[i].fd = fd, f_[i].gen++, f_[i].pos = 0;
            struct stat st = {};
            ::fstat(fd, &st);
            const FStat s = fstat_of(st);
            put(rep_, &s, sizeof s);
            return i | f_[i].gen << 4;
        }
        case OP_CLOSE: {
            File *f = file((int)u32(0));
            if (!f) return -EBADF;
            const int r = ::close(f->fd);
            f->fd = -1;
            return r ? fail() : 0;
        }
        case OP_READ: {
            File *f = file((int)u32(0));
            const uint32_t off = u32(4), want = u32(8) > CHUNK ? CHUNK : u32(8);
            if (!f) return -EBADF;
            if (f->pos != off && lseek(f->fd, (off_t)off, SEEK_SET) < 0) { f->pos = ~0u; return fail(); }
            rep_.resize(want);
            const ssize_t k = ::read(f->fd, &rep_[0], want);
            rep_.resize(k > 0 ? (size_t)k : 0);
            f->pos = k < 0 ? ~0u : off + (uint32_t)k;
            return k < 0 ? fail() : (int32_t)k;
        }
        case OP_WRITE: {
            File *f = file((int)u32(0));
            const uint32_t off = u32(4);
            if (!f) return -EBADF;
            if (n < 8) return -EINVAL;
            if (f->pos != off && lseek(f->fd, (off_t)off, SEEK_SET) < 0) { f->pos = ~0u; return fail(); }
            const ssize_t k = ::write(f->fd, p + 8, n - 8);
            f->pos = k < 0 ? ~0u : off + (uint32_t)k;
            return k < 0 ? fail() : k == 0 && n > 8 ? -ENOSPC : (int32_t)k;
        }
        case OP_SYNC: { File *f = file((int)u32(0)); return !f ? -EBADF : fsync(f->fd) ? fail() : 0; }
        case OP_TRUNC: {
            if (n < 5) return -EINVAL;
            File *f = u32(4) == ~0u ? nullptr : file((int)u32(4));
            if (f) { f->pos = ~0u; return ftruncate(f->fd, (off_t)u32(0)) ? fail() : 0; }
            return n < 9 ? -EINVAL : ::truncate(path(p + 8, n - 8).c_str(), (off_t)u32(0)) ? fail() : 0;
        }
        case OP_STAT: {
            struct stat st;
            if (n == 0 || (n == 1 && p[0] == '/')) { const FStat s = {0, 0, 1}; put(rep_, &s, sizeof s); return 0; }
            if (::stat(path(p, n).c_str(), &st)) return fail();
            const FStat s = fstat_of(st);
            put(rep_, &s, sizeof s);
            return 0;
        }
        case OP_LIST: {   // u32 how many to pass over, path -> FStat, name, 0 ... ; the result is 1 when there's more
            if (n < 4) return -EINVAL;
            const std::string dir = path(p + 4, n - 4);
            DIR *d = opendir(dir.c_str());
            if (!d) return fail();
            uint32_t skip = u32(0);
            int more = 0;
            while (dirent *e = readdir(d)) {
                if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
                if (skip) { skip--; continue; }
                const size_t l = strlen(e->d_name) + 1;
                if (rep_.size() + sizeof(FStat) + l > CHUNK) { more = 1; break; }
                struct stat st = {};
                ::stat((dir + "/" + e->d_name).c_str(), &st);
                const FStat s = fstat_of(st);
                put(rep_, &s, sizeof s);
                put(rep_, e->d_name, l);
            }
            closedir(d);
            return more;
        }
        case OP_MKDIR: return ::mkdir(path(p, n).c_str(), 0777) ? fail() : 0;
        case OP_UNLINK: return ::unlink(path(p, n).c_str()) ? fail() : 0;
        case OP_RMDIR: return ::rmdir(path(p, n).c_str()) ? fail() : 0;
        case OP_RENAME: {
            const size_t a = strnlen((const char *)p, n);
            if (a >= n) return -EINVAL;
            const std::string from = path(p, a), to = path(p + a + 1, n - a - 1);
            struct stat st;
            if (strcasecmp(from.c_str(), to.c_str()) && !::stat(to.c_str(), &st) && !S_ISDIR(st.st_mode)) ::unlink(to.c_str());   // FAT doesn't replace, and minds no case: Notes to notes is one file
            return ::rename(from.c_str(), to.c_str()) ? fail() : 0;
        }
        case OP_UTIME: { struct utimbuf t = {(time_t)u32(0), (time_t)u32(0)}; return n < 5 ? -EINVAL : ::utime(path(p + 4, n - 4).c_str(), &t) ? fail() : 0; }
        case OP_PCM_OPEN: {
            const int r = b_->pcm_open((int)u32(0));
            pcm_ = r == 0, pcm_pos_ = 0;
            const uint32_t room = b_->pcm_room();
            put(rep_, &room, 4);
            return r;
        }
        case OP_PCM_CLOSE: if (pcm_) b_->pcm_close(u32(0)); pcm_ = false; return 0;
        case OP_GROOVE: return b_->groove(u32(0));
        case OP_I2C: { const auto v = b_->i2c(); rep_.assign(v.begin(), v.end()); return (int32_t)v.size(); }
        case OP_POWER_OFF: b_->power(true); return 0;
        case OP_RESTART: b_->power(false); return 0;
        case OP_CLOCK:
            if (!n) { const uint32_t t = (uint32_t)time(nullptr); put(rep_, &t, 4); return 0; }
            b_->clock(u32(0), n > 4 ? std::string((const char *)p + 4, strnlen((const char *)p + 4, n - 4)).c_str() : "");
            return 0;
        case OP_TEST: {
            if (n < 2) return -EINVAL;
            const size_t k = std::min<size_t>(CHUNK, (size_t)(p[0] | p[1] << 8));
            rep_.resize(k);
            for (size_t i = 0; i < k; i++) rep_[i] = (char)(i * 7 + n);
            return (int32_t)n;
        }
        case OP_FRACTAL: {   // (this is also the thread that reads the wire: pieces are small)
            fractal::Piece q;
            if (n < sizeof q) return -EINVAL;
            memcpy(&q, p, sizeof q);
            if (q.n > 512 || q.most > 2000 || (uint32_t)q.n * q.most > 80000) return -EINVAL;
            rep_.resize(q.n);
            fractal::run(q, (uint8_t *)&rep_[0]);
            return q.n;
        }
        default: return -ENOSYS;
    }
}
