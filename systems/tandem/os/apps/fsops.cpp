#include "fsops.h"
#include "os.h"
#include "vfs.h"

std::string free_name(const std::string &dir, const std::string &name)
{
    if (!vfs::exists(vfs::join(dir, name))) return name;
    size_t dot = name.rfind('.');
    if (dot == std::string::npos || dot == 0) dot = name.size();
    for (int i = 2;; i++) {
        const std::string n = name.substr(0, dot) + " " + std::to_string(i) + name.substr(dot);
        if (!vfs::exists(vfs::join(dir, n))) return n;
    }
}

bool FileJob::fail(const std::string &p, int e)
{
    std::lock_guard<std::mutex> lk(mx);
    if (err.empty()) err = vfs::basename(p) + ": " + os::errstr(e);
    return false;
}
void FileJob::count(const std::string &p)
{
    vfs::Stat s;
    if (vfs::lstat(p, &s)) return;
    if (!s.isdir()) { total += s.size; return; }
    std::vector<std::string> n;
    vfs::list(p, n);
    for (auto &x : n) { if (os::check()) return; count(vfs::join(p, x)); }
}
bool FileJob::one(const std::string &a, const std::string &b)
{
    if (os::check()) return fail(a, -EINTR);
    { std::lock_guard<std::mutex> lk(mx); now = vfs::basename(a); }
    vfs::Stat s;
    int e = vfs::lstat(a, &s);
    if (e) return fail(a, e);
    if (s.islnk()) { e = vfs::symlink(s.link, b); return e ? fail(b, e) : true; }
    if (s.isdir()) {
        if (b == a || b.compare(0, a.size() + 1, a + "/") == 0) { std::lock_guard<std::mutex> lk(mx); err = "A folder can't be put into itself"; return false; }
        if (!vfs::isdir(b) && (e = vfs::mkdir(b, s.mode & 0777))) return fail(b, e);
        std::vector<std::string> n;
        if ((e = vfs::list(a, n))) return fail(a, e);
        for (auto &x : n) if (!one(vfs::join(a, x), vfs::join(b, x))) return false;
        return true;
    }
    os::FileP i, o;
    if ((e = vfs::open(a, os::RD, &i))) return fail(a, e);
    if ((e = vfs::open(b, os::WR | os::CREAT | os::TRUNC, &o, s.mode & 0777))) return fail(b, e);
    std::string buf(8192, 0);
    for (;;) {
        const long k = i->read(&buf[0], buf.size());
        if (k < 0) return fail(a, (int)k);
        if (!k) break;
        const long w = o->write(buf.data(), (size_t)k);
        if (w != k) { o = nullptr; vfs::unlink(b); return fail(b, w < 0 ? (int)w : -ENOSPC); }
        bytes += (uint64_t)k;
        if (os::check()) { o = nullptr; vfs::unlink(b); return fail(a, -EINTR); }   // no half files
    }
    o = nullptr;
    vfs::utime(b, s.mtime);
    files++;
    return true;
}
bool FileJob::remove(const std::string &p)
{
    if (os::check()) return fail(p, -EINTR);
    { std::lock_guard<std::mutex> lk(mx); now = vfs::basename(p); }
    vfs::Stat s;
    int e = vfs::lstat(p, &s);
    if (e) return fail(p, e);
    if (s.isdir()) {
        std::vector<std::string> n;
        if ((e = vfs::list(p, n))) return fail(p, e);
        for (auto &x : n) if (!remove(vfs::join(p, x))) return false;
        if ((e = vfs::rmdir(p))) return fail(p, e);
        return true;
    }
    if ((e = vfs::unlink(p))) return fail(p, e);
    files++;
    return true;
}

std::shared_ptr<FileJob> file_job(FileJob::Kind k, std::vector<std::string> from, std::string to)
{
    auto j = std::make_shared<FileJob>();
    j->kind = k, j->from = std::move(from), j->to = to;
    static const char *const N[] = {"cp", "mv", "rm"};
    j->pid = os::spawn(N[k], std::string(N[k]) + " (Files)", 10 * 1024, 0, [j] {
        if (j->kind != FileJob::DELETE) for (auto &p : j->from) j->count(p);
        for (auto &p : j->from) {
            if (j->kind == FileJob::DELETE) { if (!j->remove(p)) break; continue; }
            if (j->kind == FileJob::MOVE && vfs::dirname(p) == j->to) continue;
            const std::string b = vfs::join(j->to, free_name(j->to, vfs::basename(p)));
            if (j->kind == FileJob::MOVE && vfs::rename(p, b) == 0) { j->files++; continue; }   // the same disk: at once
            if (!j->one(p, b)) break;
            if (j->kind == FileJob::MOVE && !j->remove(p)) break;
        }
        j->done = true;
        return 0;
    });
    if (j->pid < 0) { std::lock_guard<std::mutex> lk(j->mx); j->err = "Not enough memory"; j->done = true; }
    return j;
}
