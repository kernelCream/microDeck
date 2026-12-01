// File commands: ls cat cp mv rm mkdir rmdir touch ln stat file du df chmod chown chgrp find tree
// mktemp truncate dd mount umount lsblk.
#include "common.h"
#include "../shell/shell.h"
#include "../port.h"
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <algorithm>
#include <map>

using namespace cmd;

static std::string join_path(const std::string &d, const std::string &n) { return d == "/" ? "/" + n : (d.empty() ? n : (d.back() == '/' ? d + n : d + "/" + n)); }

// ---------------------------------------------------------------- ls
namespace {
struct LsEnt {
    std::string name, path;
    vfs::Stat st;
    bool ok = true;
    bool target_dir = false, target_ok = true;
    vfs::Stat tst;
};

struct Ls {
    bool all = false, almost = false, longf = false, human = false, rec = false, one = false, bytime = false, bysize = false, rev = false;
    bool dirs = false, classify = false, slash = false, inode = false, numeric = false, nogroup = false, noowner = false, color = false;
    bool across = false, commas = false, deref = false, sizes = false, unsorted = false, byext = false, natural = false, dirsfirst = false;
    bool fulltime = false, quote = false, columns = false;
    int cols = 80;
    int ret = 0;
    bool first_dir = true;

    std::string colorof(const LsEnt &e) const
    {
        unsigned m = e.st.mode;
        if (e.st.islnk()) return e.target_ok ? "01;36" : "40;31;01";
        if ((m & vfs::T_MASK) == vfs::T_DIR) {
            if ((m & 01000) && (m & 2)) return "30;42";
            if (m & 2) return "34;42";
            if (m & 01000) return "37;44";
            return "01;34";
        }
        if ((m & vfs::T_MASK) == vfs::T_CHR) return "40;33;01";
        if ((m & vfs::T_MASK) == vfs::T_FIFO) return "40;33";
        if (m & 04000) return "37;41";
        if (m & 02000) return "30;43";
        if (m & 0111) return "01;32";
        std::string n = util::lower(e.name);
        size_t dot = n.rfind('.');
        std::string ext = dot == std::string::npos ? "" : n.substr(dot + 1);
        static const char *const arch[] = {"tar", "tgz", "gz", "zip", "bz2", "xz", "7z", "rar", "deb", "rpm", "jar", "zst", "lz", "bin", nullptr};
        static const char *const img[] = {"jpg", "jpeg", "png", "gif", "bmp", "svg", "webp", "tif", "tiff", "ico", "ppm", nullptr};
        static const char *const aud[] = {"mp3", "wav", "ogg", "flac", "m4a", "aac", "mid", "midi", "opus", nullptr};
        for (int i = 0; arch[i]; i++) if (ext == arch[i]) return "01;31";
        for (int i = 0; img[i]; i++) if (ext == img[i]) return "01;35";
        for (int i = 0; aud[i]; i++) if (ext == aud[i]) return "00;36";
        return "";
    }
    std::string indicator(const LsEnt &e) const
    {
        if (!classify && !slash) return "";
        unsigned t = e.st.mode & vfs::T_MASK;
        if (t == vfs::T_DIR) return "/";
        if (!classify) return "";
        if (t == vfs::T_LNK) return longf ? "" : "@";
        if (t == vfs::T_FIFO) return "|";
        if (e.st.mode & 0111) return "*";
        return "";
    }
    std::string qname(const std::string &n) const
    {
        if (quote) return "\"" + n + "\"";
        if (!os::isatty(1)) return n;
        bool needq = n.find_first_of(" \t'\"$`\\!*?()[]{}&;|<>#~") != std::string::npos;
        if (!needq) return n;
        if (n.find('\'') == std::string::npos) return "'" + n + "'";
        return "\"" + n + "\"";
    }
    std::string display(const LsEnt &e) const
    {
        std::string n = qname(e.name);
        std::string c = color ? colorof(e) : "";
        std::string s = c.empty() ? n : "\033[" + c + "m" + n + "\033[0m";
        return s + indicator(e);
    }
    int width(const LsEnt &e) const { return util::utf8_width(qname(e.name) + indicator(e)); }

    static int natcmp(const std::string &a, const std::string &b)
    {
        size_t i = 0, j = 0;
        while (i < a.size() && j < b.size()) {
            if (isdigit((unsigned char)a[i]) && isdigit((unsigned char)b[j])) {
                size_t i2 = i, j2 = j;
                while (i2 < a.size() && isdigit((unsigned char)a[i2])) i2++;
                while (j2 < b.size() && isdigit((unsigned char)b[j2])) j2++;
                long long x = atoll(a.substr(i, i2 - i).c_str()), y = atoll(b.substr(j, j2 - j).c_str());
                if (x != y) return x < y ? -1 : 1;
                i = i2, j = j2;
                continue;
            }
            if (a[i] != b[j]) return (unsigned char)a[i] < (unsigned char)b[j] ? -1 : 1;
            i++, j++;
        }
        return (a.size() - i) < (b.size() - j) ? -1 : (a.size() - i) > (b.size() - j);
    }

    void sort(std::vector<LsEnt> &v) const
    {
        if (unsorted) return;
        std::stable_sort(v.begin(), v.end(), [&](const LsEnt &a, const LsEnt &b) {
            if (dirsfirst && a.st.isdir() != b.st.isdir()) return a.st.isdir();
            int c = 0;
            if (bysize && a.st.size != b.st.size) c = a.st.size > b.st.size ? -1 : 1;
            else if (bytime && a.st.mtime != b.st.mtime) c = a.st.mtime > b.st.mtime ? -1 : 1;
            else if (byext) {
                size_t da = a.name.rfind('.'), db = b.name.rfind('.');
                std::string ea = da == std::string::npos || da == 0 ? "" : a.name.substr(da), eb = db == std::string::npos || db == 0 ? "" : b.name.substr(db);
                c = ea < eb ? -1 : ea > eb ? 1 : 0;
                if (!c) c = a.name < b.name ? -1 : a.name > b.name;
            } else if (natural) c = natcmp(a.name, b.name);
            if (!c) c = a.name < b.name ? -1 : a.name > b.name ? 1 : 0;
            return rev ? c > 0 : c < 0;
        });
    }

    std::string size_str(uint64_t s) const { return human ? os::human(s) : std::to_string(s); }
    uint64_t blocks(const LsEnt &e) const
    {
        if (procfs_like(e.path)) return 0;
        if (e.st.isdir()) return 4;
        return (e.st.size + 4095) / 4096 * 4;
    }
    static bool procfs_like(const std::string &p) { return !p.compare(0, 5, "/proc") || !p.compare(0, 4, "/sys") || !p.compare(0, 4, "/dev"); }

    void print_long(std::vector<LsEnt> &v) const
    {
        size_t wl = 1, wu = 1, wg = 1, ws = 1, wi = 1, wb = 1;
        std::vector<std::string> us, gs, ss;
        for (auto &e : v) {
            us.push_back(numeric ? std::to_string(e.st.uid) : users::uname(e.st.uid));
            gs.push_back(numeric ? std::to_string(e.st.gid) : users::gname(e.st.gid));
            if ((e.st.mode & vfs::T_MASK) == vfs::T_CHR) ss.push_back(os::format("%d, %d", 1, (int)(e.st.ino % 10)));
            else ss.push_back(size_str(e.st.size));
            wl = std::max(wl, std::to_string(e.st.nlink).size());
            wu = std::max(wu, us.back().size());
            wg = std::max(wg, gs.back().size());
            ws = std::max(ws, ss.back().size());
            wi = std::max(wi, std::to_string(e.st.ino).size());
            wb = std::max(wb, (human ? os::human(blocks(e) * 1024) : std::to_string(blocks(e))).size());
        }
        std::string o;
        for (size_t k = 0; k < v.size(); k++) {
            auto &e = v[k];
            if (inode) o += os::format("%*llu ", (int)wi, (unsigned long long)e.st.ino);
            if (sizes) o += os::format("%*s ", (int)wb, human ? os::human(blocks(e) * 1024).c_str() : std::to_string(blocks(e)).c_str());
            o += vfs::mode_string(e.st.mode) + " ";
            o += os::format("%*d ", (int)wl, e.st.nlink);
            if (!noowner) o += os::format("%-*s ", (int)wu, us[k].c_str());
            if (!nogroup) o += os::format("%-*s ", (int)wg, gs[k].c_str());
            o += os::format("%*s ", (int)ws, ss[k].c_str());
            if (fulltime) {
                struct tm tm;
                localtime_r(&e.st.mtime, &tm);
                char b[48];
                strftime(b, sizeof b, "%Y-%m-%d %H:%M:%S.000000000 %z", &tm);
                o += std::string(b) + " ";
            } else o += fmt_time(e.st.mtime, true) + " ";
            o += display(e);
            if (e.st.islnk()) {
                o += " -> ";
                LsEnt t;
                t.name = e.st.link;
                t.st = e.tst;
                t.target_ok = e.target_ok;
                if (color && e.target_ok) {
                    std::string c = colorof(t);
                    o += c.empty() ? e.st.link : "\033[" + c + "m" + e.st.link + "\033[0m";
                } else o += e.st.link;
            }
            o += "\n";
            if (o.size() > 1024) { out(o); o.clear(); }
        }
        out(o);
    }

    void print_cols(std::vector<LsEnt> &v) const
    {
        if (v.empty()) return;
        std::string o;
        if (one || (!columns && !os::isatty(1) && !across && !commas)) {
            for (auto &e : v) {
                if (inode) o += std::to_string(e.st.ino) + " ";
                if (sizes) o += std::to_string(blocks(e)) + " ";
                o += display(e) + "\n";
            }
            out(o);
            return;
        }
        std::vector<int> w;
        for (auto &e : v) w.push_back(width(e) + (inode ? (int)std::to_string(e.st.ino).size() + 1 : 0) + (sizes ? (int)std::to_string(blocks(e)).size() + 1 : 0));
        if (commas) {
            int col = 0;
            for (size_t k = 0; k < v.size(); k++) {
                std::string piece = display(v[k]) + (k + 1 < v.size() ? "," : "");
                int pw = w[k] + 1;
                if (col && col + pw + 1 > cols) { o += "\n"; col = 0; }
                else if (col) { o += " "; col++; }
                o += piece;
                col += pw;
            }
            out(o + "\n");
            return;
        }
        // the most columns that fit (GNU's algorithm: columns of different widths)
        int n = (int)v.size();
        int best = 1;
        std::vector<int> bestw = {*std::max_element(w.begin(), w.end())};
        for (int c = std::min(n, cols / 3 + 1); c > 1; c--) {
            int rows = (n + c - 1) / c;
            if (!across && (rows - 1) * c >= n && rows > 1) {}
            std::vector<int> cw(c, 0);
            for (int k = 0; k < n; k++) {
                int col = across ? k % c : k / rows;
                if (col >= c) { cw.clear(); break; }
                cw[col] = std::max(cw[col], w[k]);
            }
            if (cw.empty()) continue;
            int total = 0;
            for (int i = 0; i < c; i++) total += cw[i] + (i + 1 < c ? 2 : 0);
            if (total <= cols) { best = c; bestw = cw; break; }
        }
        int rows = (n + best - 1) / best;
        for (int r = 0; r < rows; r++) {
            for (int c = 0; c < best; c++) {
                int k = across ? r * best + c : c * rows + r;
                if (k >= n) break;
                const LsEnt &e = v[k];
                std::string cell;
                if (inode) cell += std::to_string(e.st.ino) + " ";
                if (sizes) cell += std::to_string(blocks(e)) + " ";
                cell += display(e);
                o += cell;
                int next = across ? k + 1 : k + rows;
                if (c + 1 < best && next < n) o += std::string(bestw[c] - w[k] + 2, ' ');
            }
            o += "\n";
            if (o.size() > 1024) { out(o); o.clear(); }
        }
        out(o);
    }

    LsEnt make(const std::string &path, const std::string &name)
    {
        LsEnt e;
        e.name = name;
        e.path = path;
        int r = deref ? vfs::stat(path, &e.st) : vfs::lstat(path, &e.st);
        if (r) {
            if (deref && vfs::lstat(path, &e.st) == 0) {}
            else { e.ok = false; return e; }
        }
        if (e.st.islnk()) {
            e.target_ok = vfs::stat(path, &e.tst) == 0;
            e.target_dir = e.target_ok && e.tst.isdir();
        }
        return e;
    }

    void list_dir(const std::string &path, bool header)
    {
        std::vector<std::string> names;
        int r = vfs::list(path, names);
        if (r) {
            eprintf("ls: cannot open directory '%s': %s\n", path.c_str(), os::errstr(r));
            ret = 2;
            return;
        }
        if (header) {
            if (!first_dir) out("\n");
            os::printf("%s:\n", path.c_str());
        }
        first_dir = false;
        std::vector<LsEnt> v;
        if (all) {
            LsEnt d = make(path, ".");
            v.push_back(d);
            LsEnt dd = make(vfs::dirname(vfs::abspath(path)), "..");
            v.push_back(dd);
        }
        for (auto &n : names) {
            if (n[0] == '.' && !all && !almost) continue;
            LsEnt e = make(join_path(path, n), n);
            if (!e.ok) continue;
            v.push_back(e);
        }
        sort(v);
        if (longf || sizes) {
            uint64_t tot = 0;
            for (auto &e : v) tot += blocks(e);
            os::printf("total %s\n", human ? os::human(tot * 1024).c_str() : std::to_string(tot).c_str());
        }
        if (longf) print_long(v);
        else print_cols(v);
        if (rec)
            for (auto &e : v) {
                if (e.name == "." || e.name == "..") continue;
                if (e.st.isdir() && !e.st.islnk()) list_dir(e.path, true);
                if (stop()) return;
            }
    }
};
}  // namespace

DCMD(ls, 12, "list directory contents")
{
    Ls l;
    l.cols = term_cols();
    std::string color = "never";
    os::Getopt g(argc, argv, "aAlhR1tSrdFpinogCxmLsUXvcuQ",
                 "all=a,almost-all=A,human-readable=h,recursive=R,reverse=r,directory=d,classify=F,inode=i,numeric-uid-gid=n,"
                 "color:=#300,colour:=#300,dereference=L,size=s,group-directories-first=#301,full-time=#302,quote-name=Q,help=#303,literal=#304,"
                 "indicator-style:=#305,sort:=#306,time-style:=#307,format:=#308,width:=#309");
    int c;
    bool color_given = false;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 'a': l.all = true; break;
            case 'A': l.almost = true; break;
            case 'l': l.longf = true; break;
            case 'h': l.human = true; break;
            case 'R': l.rec = true; break;
            case '1': l.one = true; break;
            case 't': l.bytime = true; break;
            case 'S': l.bysize = true; break;
            case 'r': l.rev = true; break;
            case 'd': l.dirs = true; break;
            case 'F': l.classify = true; break;
            case 'p': l.slash = true; break;
            case 'i': l.inode = true; break;
            case 'n': l.numeric = true; l.longf = true; break;
            case 'o': l.nogroup = true; l.longf = true; break;
            case 'g': l.noowner = true; l.longf = true; break;
            case 'C': l.columns = true; l.one = false; break;
            case 'x': l.across = true; break;
            case 'm': l.commas = true; break;
            case 'L': l.deref = true; break;
            case 's': l.sizes = true; break;
            case 'U': l.unsorted = true; break;
            case 'X': l.byext = true; break;
            case 'v': l.natural = true; break;
            case 'Q': l.quote = true; break;
            case 'c': case 'u': break;
            case 300: color = g.arg ? g.arg : "always"; color_given = true; break;
            case 301: l.dirsfirst = true; break;
            case 302: l.fulltime = true; l.longf = true; break;
            case 303:
                out("Usage: ls [OPTION]... [FILE]...\nList information about the FILEs (the current directory by default).\n"
                    "  -a, --all            do not ignore entries starting with .\n  -A, --almost-all     do not list implied . and ..\n"
                    "  -d, --directory      list directories themselves, not their contents\n  -F, --classify       append indicator (one of */=>@|) to entries\n"
                    "  -h, --human-readable with -l and -s, print sizes like 1K 234M 2G etc.\n  -i, --inode          print the index number of each file\n"
                    "  -l                   use a long listing format\n  -r, --reverse        reverse order while sorting\n"
                    "  -R, --recursive      list subdirectories recursively\n  -S                   sort by file size, largest first\n"
                    "  -t                   sort by time, newest first\n  -1                   list one file per line\n"
                    "      --color[=WHEN]   color the output WHEN (always, auto, never)\n");
                return 0;
            case 304: break;
            case 305: if (g.arg && !strcmp(g.arg, "slash")) l.slash = true; else if (g.arg && !strcmp(g.arg, "classify")) l.classify = true; break;
            case 306:
                if (!g.arg) break;
                if (!strcmp(g.arg, "size")) l.bysize = true;
                else if (!strcmp(g.arg, "time")) l.bytime = true;
                else if (!strcmp(g.arg, "none")) l.unsorted = true;
                else if (!strcmp(g.arg, "extension")) l.byext = true;
                else if (!strcmp(g.arg, "version")) l.natural = true;
                break;
            case 307: if (g.arg && !strcmp(g.arg, "full-iso")) l.fulltime = true; break;
            case 308: if (g.arg && !strcmp(g.arg, "single-column")) l.one = true; else if (g.arg && !strcmp(g.arg, "long")) l.longf = true; else if (g.arg && !strcmp(g.arg, "commas")) l.commas = true; break;
            case 309: if (g.arg) l.cols = atoi(g.arg); break;
            default: eprintf("Try 'ls --help' for more information.\n"); return 2;
        }
    }
    (void)color_given;
    l.color = color_ok(color.c_str());
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) ops.push_back(".");
    std::vector<LsEnt> files;
    std::vector<std::string> dirs;
    for (auto &o : ops) {
        LsEnt e = l.make(o, o);
        if (!e.ok) {
            vfs::Stat st;
            int r = vfs::lstat(o, &st);
            eprintf("ls: cannot access '%s': %s\n", o.c_str(), os::errstr(r ? r : -ENOENT));
            l.ret = 2;
            continue;
        }
        bool isdir = e.st.isdir() || (e.st.islnk() && e.target_dir && !l.longf);
        if (isdir && !l.dirs) dirs.push_back(o);
        else files.push_back(e);
    }
    l.sort(files);
    if (!files.empty()) {
        if (l.longf) l.print_long(files);
        else l.print_cols(files);
        l.first_dir = false;
    }
    std::sort(dirs.begin(), dirs.end());
    if (l.rev) std::reverse(dirs.begin(), dirs.end());
    bool hdr = dirs.size() + files.size() > 1 || l.rec;
    for (auto &d : dirs) {
        l.list_dir(d, hdr);
        if (stop()) return 130;
    }
    return l.ret;
}
DCMD_ALIAS(dir_, "dir", cmd_ls, 12, "list directory contents")
static int cmd_vdir_impl(int argc, char **argv)
{
    std::vector<char *> a(argv, argv + argc);
    static char l[] = "-l";
    a.insert(a.begin() + 1, l);
    return cmd_ls((int)a.size(), a.data());
}
DCMD_ALIAS(vdir_, "vdir", cmd_vdir_impl, 12, "list directory contents in long format")

// ---------------------------------------------------------------- cat
DCMD(cat, 8, "concatenate files and print on the standard output")
{
    bool n = false, b = false, s = false, E = false, T = false, v = false;
    os::Getopt g(argc, argv, "nbsETAvetu", "number=n,number-nonblank=b,squeeze-blank=s,show-ends=E,show-tabs=T,show-all=A,show-nonprinting=v");
    int c;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 'n': n = true; break;
            case 'b': b = true; break;
            case 's': s = true; break;
            case 'E': E = true; break;
            case 'T': T = true; break;
            case 'A': v = E = T = true; break;
            case 'e': v = E = true; break;
            case 't': v = T = true; break;
            case 'v': v = true; break;
            case 'u': break;
            default: return 1;
        }
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) ops.push_back("-");
    int r = 0;
    bool plain = !(n || b || s || E || T || v);
    long line = 0;
    bool last_blank = false;
    for (auto &p : ops) {
        os::FileP f;
        if (!open_in("cat", p, &f)) { r = 1; continue; }
        if (plain) {
            char buf[1024];
            for (;;) {
                long k = f->read(buf, sizeof buf);
                if (k < 0) { if (k != -EINTR) eprintf("cat: %s: %s\n", p.c_str(), os::errstr((int)k)); r = 1; break; }
                if (k == 0) break;
                if (os::write(1, buf, k) < 0) return 1;
                if (stop()) return 130;
            }
            continue;
        }
        os::Reader rd(f);
        std::string l;
        bool nl;
        std::string o;
        while (rd.getline_nl(l, &nl)) {
            bool blank = l.empty();
            if (s && blank && last_blank) continue;
            last_blank = blank;
            if (b ? !blank : n) o += os::format("%6ld\t", ++line);
            for (unsigned char ch : l) {
                if (T && ch == '\t') { o += "^I"; continue; }
                if (v && ch >= 128) { o += "M-"; ch -= 128; }
                if (v && ch < 32 && ch != '\t') { o += '^'; o += (char)(ch + 64); continue; }
                if (v && ch == 127) { o += "^?"; continue; }
                o += (char)ch;
            }
            if (E && nl) o += '$';
            if (nl) o += '\n';
            if (o.size() > 1024) { out(o); o.clear(); if (stop()) return 130; }
        }
        out(o);
    }
    return r;
}

// ---------------------------------------------------------------- copy / move / remove
static int copy_file(const char *cmd, const std::string &src, const std::string &dst, const vfs::Stat &st, bool preserve)
{
    os::FileP in, outf;
    int e = vfs::open(src, os::RD, &in);
    if (e) { eprintf("%s: cannot open '%s' for reading: %s\n", cmd, src.c_str(), os::errstr(e)); return 1; }
    e = vfs::open(dst, os::WR | os::CREAT | os::TRUNC, &outf, st.mode & 0777);
    if (e) { eprintf("%s: cannot create regular file '%s': %s\n", cmd, dst.c_str(), os::errstr(e)); return 1; }
    char buf[1024];
    for (;;) {
        long k = in->read(buf, sizeof buf);
        if (k < 0) { eprintf("%s: error reading '%s': %s\n", cmd, src.c_str(), os::errstr((int)k)); return 1; }
        if (k == 0) break;
        long w = outf->write(buf, k);
        if (w != k) { eprintf("%s: error writing '%s': %s\n", cmd, dst.c_str(), os::errstr(w < 0 ? (int)w : -ENOSPC)); return 1; }
        if (stop()) return 130;
    }
    outf.reset();
    if (preserve) {
        vfs::chmod(dst, st.mode & 07777);
        vfs::utime(dst, st.mtime);
        if (os::self()->euid == 0) vfs::chown(dst, st.uid, st.gid);
    }
    return 0;
}

namespace {
struct CpOpts { bool rec = false, preserve = false, force = false, inter = false, noclob = false, verbose = false, update = false, deref = true, symlink = false; };
}

static bool ask(const char *q)
{
    eprintf("%s", q);
    os::FileP t = os::tty();
    char c = 0, x;
    if (t->read(&c, 1) <= 0) return false;
    while (c != '\n' && t->read(&x, 1) == 1 && x != '\n') {}
    return c == 'y' || c == 'Y';
}

static int cp_one(const CpOpts &o, const std::string &src, const std::string &dst)
{
    vfs::Stat st;
    int e = o.deref ? vfs::stat(src, &st) : vfs::lstat(src, &st);
    if (e) { eprintf("cp: cannot stat '%s': %s\n", src.c_str(), os::errstr(e)); return 1; }
    vfs::Stat dt;
    bool dexists = vfs::stat(dst, &dt) == 0;
    if (dexists && st.ino == dt.ino) {
        std::string a, b;
        if (vfs::realpath(src, &a) == 0 && vfs::realpath(dst, &b) == 0 && a == b) {
            eprintf("cp: '%s' and '%s' are the same file\n", src.c_str(), dst.c_str());
            return 1;
        }
    }
    if (st.islnk() && !o.deref) {
        if (dexists) vfs::unlink(dst);
        int r = vfs::symlink(st.link, dst);
        if (r) { eprintf("cp: cannot create symbolic link '%s': %s\n", dst.c_str(), os::errstr(r)); return 1; }
        return 0;
    }
    if (st.isdir()) {
        if (!o.rec) { eprintf("cp: -r not specified; omitting directory '%s'\n", src.c_str()); return 1; }
        std::string a, b;
        if (vfs::realpath(src, &a) == 0 && vfs::realpath(vfs::dirname(vfs::abspath(dst)), &b) == 0 && (b + "/" + vfs::basename(dst) + "/").compare(0, a.size() + 1, a + "/") == 0) {
            eprintf("cp: cannot copy a directory, '%s', into itself, '%s'\n", src.c_str(), dst.c_str());
            return 1;
        }
        if (!dexists) {
            int r = vfs::mkdir(dst, st.mode & 0777);
            if (r) { eprintf("cp: cannot create directory '%s': %s\n", dst.c_str(), os::errstr(r)); return 1; }
            if (o.verbose) os::printf("'%s' -> '%s'\n", src.c_str(), dst.c_str());
        } else if (!dt.isdir()) { eprintf("cp: cannot overwrite non-directory '%s' with directory '%s'\n", dst.c_str(), src.c_str()); return 1; }
        std::vector<std::string> names;
        vfs::list(src, names);
        int r = 0;
        for (auto &n : names) {
            if (cp_one(o, join_path(src, n), join_path(dst, n))) r = 1;
            if (stop()) return 130;
        }
        if (o.preserve) { vfs::chmod(dst, st.mode & 07777); vfs::utime(dst, st.mtime); }
        return r;
    }
    if (dexists) {
        if (dt.isdir()) { eprintf("cp: cannot overwrite directory '%s' with non-directory\n", dst.c_str()); return 1; }
        if (o.noclob) return 0;
        if (o.update && dt.mtime >= st.mtime) return 0;
        if (o.inter && !ask(os::format("cp: overwrite '%s'? ", dst.c_str()).c_str())) return 0;
        if (o.force && vfs::access(dst, vfs::W_OK_)) vfs::unlink(dst);
    }
    int r = copy_file("cp", src, dst, st, o.preserve);
    if (!r && o.verbose) os::printf("'%s' -> '%s'\n", src.c_str(), dst.c_str());
    return r;
}

DCMD(cp, 12, "copy files and directories")
{
    CpOpts o;
    std::string target;
    bool no_target_dir = false;
    os::Getopt g(argc, argv, "rRapfinvuPLdst:T", "recursive=r,archive=a,preserve=p,force=f,interactive=i,no-clobber=n,verbose=v,update=u,"
                                                "no-dereference=P,dereference=L,target-directory:=t,no-target-directory=T,symbolic-link=s");
    int c;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 'r': case 'R': o.rec = true; break;
            case 'a': o.rec = o.preserve = true; o.deref = false; break;
            case 'p': o.preserve = true; break;
            case 'f': o.force = true; o.inter = false; break;
            case 'i': o.inter = true; o.noclob = false; break;
            case 'n': o.noclob = true; break;
            case 'v': o.verbose = true; break;
            case 'u': o.update = true; break;
            case 'P': case 'd': o.deref = false; break;
            case 'L': o.deref = true; break;
            case 's': o.symlink = true; break;
            case 't': target = g.arg; break;
            case 'T': no_target_dir = true; break;
            default: eprintf("Try 'cp --help' for more information.\n"); return 1;
        }
    }
    if (o.rec && !o.preserve) {
        // -r copies links as links (like GNU cp -r without -L)
        bool l = false;
        for (int i = 1; i < g.ind; i++) if (!strcmp(argv[i], "-L") || !strcmp(argv[i], "--dereference")) l = true;
        if (!l) o.deref = false;
    }
    auto ops = operands(argc, argv, g.ind);
    if (target.empty()) {
        if (ops.size() < 2) {
            if (ops.empty()) eprintf("cp: missing file operand\n");
            else eprintf("cp: missing destination file operand after '%s'\n", ops[0].c_str());
            eprintf("Try 'cp --help' for more information.\n");
            return 1;
        }
        target = ops.back();
        ops.pop_back();
    }
    bool tdir = vfs::isdir(target) && !no_target_dir;
    if (ops.size() > 1 && !tdir) { eprintf("cp: target '%s' is not a directory\n", target.c_str()); return 1; }
    int r = 0;
    for (auto &s : ops) {
        std::string dst = tdir ? join_path(target, vfs::basename(s)) : target;
        if (o.symlink) {
            int e = vfs::symlink(s, dst);
            if (e) { eprintf("cp: cannot create symbolic link '%s': %s\n", dst.c_str(), os::errstr(e)); r = 1; }
            continue;
        }
        if (cp_one(o, s, dst)) r = 1;
    }
    return r;
}

static int rm_tree(const std::string &p, bool verbose)
{
    vfs::Stat st;
    if (vfs::lstat(p, &st)) return 1;
    if (st.isdir()) {
        std::vector<std::string> names;
        int e = vfs::list(p, names);
        if (e) { eprintf("rm: cannot remove '%s': %s\n", p.c_str(), os::errstr(e)); return 1; }
        int r = 0;
        for (auto &n : names) {
            if (rm_tree(join_path(p, n), verbose)) r = 1;
            if (stop()) return 130;
        }
        e = vfs::rmdir(p);
        if (e) { eprintf("rm: cannot remove '%s': %s\n", p.c_str(), os::errstr(e)); return 1; }
        if (verbose) os::printf("removed directory '%s'\n", p.c_str());
        return r;
    }
    int e = vfs::unlink(p);
    if (e) { eprintf("rm: cannot remove '%s': %s\n", p.c_str(), os::errstr(e)); return 1; }
    if (verbose) os::printf("removed '%s'\n", p.c_str());
    return 0;
}

static int mv_one(const std::string &src, const std::string &dst, bool inter, bool noclob, bool force, bool verbose, bool update)
{
    vfs::Stat st, dt;
    int e = vfs::lstat(src, &st);
    if (e) { eprintf("mv: cannot stat '%s': %s\n", src.c_str(), os::errstr(e)); return 1; }
    bool dexists = vfs::lstat(dst, &dt) == 0;
    if (dexists) {
        if (noclob) return 0;
        if (update && dt.mtime >= st.mtime) return 0;
        if (inter && !force && !ask(os::format("mv: overwrite '%s'? ", dst.c_str()).c_str())) return 0;
    }
    e = vfs::rename(src, dst);
    if (e == -EXDEV) {
        // across filesystems: copy then remove
        CpOpts o;
        o.rec = true;
        o.preserve = true;
        o.deref = false;
        if (cp_one(o, src, dst)) return 1;
        if (rm_tree(src, false)) return 1;
        e = 0;
    }
    if (e) {
        if (e == -EINVAL) eprintf("mv: cannot move '%s' to a subdirectory of itself, '%s'\n", src.c_str(), dst.c_str());
        else eprintf("mv: cannot move '%s' to '%s': %s\n", src.c_str(), dst.c_str(), os::errstr(e));
        return 1;
    }
    if (verbose) os::printf("renamed '%s' -> '%s'\n", src.c_str(), dst.c_str());
    return 0;
}

DCMD(mv, 12, "move (rename) files")
{
    bool inter = false, noclob = false, force = false, verbose = false, update = false, notd = false;
    std::string target;
    os::Getopt g(argc, argv, "finvut:T", "force=f,interactive=i,no-clobber=n,verbose=v,update=u,target-directory:=t,no-target-directory=T");
    int c;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 'f': force = true; inter = false; noclob = false; break;
            case 'i': inter = true; noclob = false; break;
            case 'n': noclob = true; break;
            case 'v': verbose = true; break;
            case 'u': update = true; break;
            case 't': target = g.arg; break;
            case 'T': notd = true; break;
            default: eprintf("Try 'mv --help' for more information.\n"); return 1;
        }
    }
    auto ops = operands(argc, argv, g.ind);
    if (target.empty()) {
        if (ops.size() < 2) {
            if (ops.empty()) eprintf("mv: missing file operand\n");
            else eprintf("mv: missing destination file operand after '%s'\n", ops[0].c_str());
            eprintf("Try 'mv --help' for more information.\n");
            return 1;
        }
        target = ops.back();
        ops.pop_back();
    }
    bool tdir = vfs::isdir(target) && !notd;
    if (ops.size() > 1 && !tdir) { eprintf("mv: target '%s' is not a directory\n", target.c_str()); return 1; }
    int r = 0;
    for (auto &s : ops)
        if (mv_one(s, tdir ? join_path(target, vfs::basename(s)) : target, inter, noclob, force, verbose, update)) r = 1;
    return r;
}

DCMD(rm, 10, "remove files or directories")
{
    bool rec = false, force = false, inter = false, verbose = false, dirs = false, inter_once = false, no_preserve = false;
    os::Getopt g(argc, argv, "rRfiIvd", "recursive=r,force=f,interactive=i,verbose=v,dir=d,no-preserve-root=#300,preserve-root=#301");
    int c;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 'r': case 'R': rec = true; break;
            case 'f': force = true; inter = false; break;
            case 'i': inter = true; force = false; break;
            case 'I': inter_once = true; break;
            case 'v': verbose = true; break;
            case 'd': dirs = true; break;
            case 300: no_preserve = true; break;
            case 301: break;
            default: eprintf("Try 'rm --help' for more information.\n"); return 1;
        }
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) {
        if (force) return 0;
        eprintf("rm: missing operand\nTry 'rm --help' for more information.\n");
        return 1;
    }
    if (inter_once && (ops.size() > 3 || rec) &&
        !ask(os::format("rm: remove %d argument%s%s? ", (int)ops.size(), ops.size() > 1 ? "s" : "", rec ? " recursively" : "").c_str()))
        return 0;
    int r = 0;
    for (auto &p : ops) {
        std::string ap = vfs::abspath(p);
        if (ap == "/" && rec && !no_preserve) {
            eprintf("rm: it is dangerous to operate recursively on '/'\nrm: use --no-preserve-root to override this failsafe\n");
            r = 1;
            continue;
        }
        std::string b = vfs::basename(p);
        if (b == "." || b == "..") { eprintf("rm: refusing to remove '.' or '..' directory: skipping '%s'\n", p.c_str()); r = 1; continue; }
        vfs::Stat st;
        int e = vfs::lstat(p, &st);
        if (e) {
            if (!force) { eprintf("rm: cannot remove '%s': %s\n", p.c_str(), os::errstr(e)); r = 1; }
            continue;
        }
        if (st.isdir()) {
            if (!rec && !dirs) { eprintf("rm: cannot remove '%s': Is a directory\n", p.c_str()); r = 1; continue; }
            if (inter && !ask(os::format("rm: descend into directory '%s'? ", p.c_str()).c_str())) continue;
            if (!rec) {
                e = vfs::rmdir(p);
                if (e) { eprintf("rm: cannot remove '%s': %s\n", p.c_str(), os::errstr(e)); r = 1; }
                else if (verbose) os::printf("removed directory '%s'\n", p.c_str());
                continue;
            }
            if (rm_tree(p, verbose)) r = 1;
            continue;
        }
        if (inter && !ask(os::format("rm: remove %s '%s'? ", st.islnk() ? "symbolic link" : st.size ? "regular file" : "regular empty file", p.c_str()).c_str())) continue;
        if (!force && !inter && !st.islnk() && os::isatty(0) && vfs::access(p, vfs::W_OK_) != 0 && os::self()->euid != 0) {
            if (!ask(os::format("rm: remove write-protected regular file '%s'? ", p.c_str()).c_str())) continue;
        }
        e = vfs::unlink(p);
        if (e) { eprintf("rm: cannot remove '%s': %s\n", p.c_str(), os::errstr(e)); r = 1; }
        else if (verbose) os::printf("removed '%s'\n", p.c_str());
    }
    return r;
}

DCMD(mkdir, 8, "make directories")
{
    bool parents = false, verbose = false;
    unsigned mode = 0777;
    bool have_mode = false;
    os::Getopt g(argc, argv, "pvm:", "parents=p,verbose=v,mode:=m");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'p') parents = true;
        else if (c == 'v') verbose = true;
        else if (c == 'm') {
            if (!parse_mode(g.arg, 0777 & ~os::self()->umask, true, &mode, 0)) { eprintf("mkdir: invalid mode '%s'\n", g.arg); return 1; }
            have_mode = true;
        } else { eprintf("Try 'mkdir --help' for more information.\n"); return 1; }
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) { eprintf("mkdir: missing operand\nTry 'mkdir --help' for more information.\n"); return 1; }
    int r = 0;
    for (auto &p : ops) {
        if (parents) {
            std::string ap = vfs::abspath(p), cur;
            for (auto &comp : util::split(ap, '/')) {
                if (comp.empty()) continue;
                cur += "/" + comp;
                if (vfs::isdir(cur)) continue;
                int e = vfs::mkdir(cur, 0777);
                if (e) { eprintf("mkdir: cannot create directory '%s': %s\n", cur.c_str(), os::errstr(e)); r = 1; break; }
                if (verbose) os::printf("mkdir: created directory '%s'\n", cur.c_str());
            }
            if (have_mode) vfs::chmod(p, mode);
            continue;
        }
        int e = vfs::mkdir(p, 0777);
        if (e) { eprintf("mkdir: cannot create directory '%s': %s\n", p.c_str(), os::errstr(e)); r = 1; continue; }
        if (have_mode) vfs::chmod(p, mode);
        if (verbose) os::printf("mkdir: created directory '%s'\n", p.c_str());
    }
    return r;
}

DCMD(rmdir, 6, "remove empty directories")
{
    bool parents = false, verbose = false, ignore = false;
    os::Getopt g(argc, argv, "pv", "parents=p,verbose=v,ignore-fail-on-non-empty=#300");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'p') parents = true;
        else if (c == 'v') verbose = true;
        else if (c == 300) ignore = true;
        else return 1;
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) { eprintf("rmdir: missing operand\n"); return 1; }
    int r = 0;
    for (auto &p : ops) {
        std::string cur = p;
        for (;;) {
            int e = vfs::rmdir(cur);
            if (e) {
                if (!(ignore && e == -ENOTEMPTY)) { eprintf("rmdir: failed to remove '%s': %s\n", cur.c_str(), os::errstr(e)); r = 1; }
                break;
            }
            if (verbose) os::printf("rmdir: removing directory, '%s'\n", cur.c_str());
            if (!parents) break;
            std::string d = vfs::dirname(cur);
            if (d == "." || d == "/" || d == cur) break;
            cur = d;
        }
    }
    return r;
}

DCMD(touch, 8, "change file timestamps")
{
    bool nocreate = false;
    time_t t = time(nullptr);
    os::Getopt g(argc, argv, "acmd:r:t:h", "no-create=c,date:=d,reference:=r,no-dereference=h");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'c') nocreate = true;
        else if (c == 'd') {
            std::vector<std::string> a = {"date", "-d", g.arg, "+%s"};
            // reuse date's parser through the shell
            std::string s = g.arg;
            long long v;
            if (s[0] == '@' && util::to_long(s.substr(1), &v)) t = (time_t)v;
            else {
                struct tm tm = {};
                int Y, M, D, h = 0, mi = 0, se = 0;
                if (sscanf(s.c_str(), "%d-%d-%d %d:%d:%d", &Y, &M, &D, &h, &mi, &se) >= 3) {
                    tm.tm_year = Y - 1900, tm.tm_mon = M - 1, tm.tm_mday = D, tm.tm_hour = h, tm.tm_min = mi, tm.tm_sec = se, tm.tm_isdst = -1;
                    t = mktime(&tm);
                } else { eprintf("touch: invalid date format '%s'\n", g.arg); return 1; }
            }
            (void)a;
        } else if (c == 'r') {
            vfs::Stat st;
            int e = vfs::stat(g.arg, &st);
            if (e) { eprintf("touch: failed to get attributes of '%s': %s\n", g.arg, os::errstr(e)); return 1; }
            t = st.mtime;
        } else if (c == 't') {
            // [[CC]YY]MMDDhhmm[.ss]
            std::string s = g.arg, sec = "0";
            size_t dot = s.find('.');
            if (dot != std::string::npos) { sec = s.substr(dot + 1); s = s.substr(0, dot); }
            time_t now = time(nullptr);
            struct tm tm;
            localtime_r(&now, &tm);
            if (s.size() == 12) { tm.tm_year = atoi(s.substr(0, 4).c_str()) - 1900; s = s.substr(4); }
            else if (s.size() == 10) { int yy = atoi(s.substr(0, 2).c_str()); tm.tm_year = (yy < 69 ? 100 + yy : yy); s = s.substr(2); }
            if (s.size() != 8) { eprintf("touch: invalid date format '%s'\n", g.arg); return 1; }
            tm.tm_mon = atoi(s.substr(0, 2).c_str()) - 1;
            tm.tm_mday = atoi(s.substr(2, 2).c_str());
            tm.tm_hour = atoi(s.substr(4, 2).c_str());
            tm.tm_min = atoi(s.substr(6, 2).c_str());
            tm.tm_sec = atoi(sec.c_str());
            tm.tm_isdst = -1;
            t = mktime(&tm);
        } else if (c == 'a' || c == 'm' || c == 'h') {
        } else { eprintf("Try 'touch --help' for more information.\n"); return 1; }
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) { eprintf("touch: missing file operand\nTry 'touch --help' for more information.\n"); return 1; }
    int r = 0;
    for (auto &p : ops) {
        if (!vfs::exists(p)) {
            if (nocreate) continue;
            os::FileP f;
            int e = vfs::open(p, os::WR | os::CREAT, &f);
            if (e) { eprintf("touch: cannot touch '%s': %s\n", p.c_str(), os::errstr(e)); r = 1; continue; }
        }
        int e = vfs::utime(p, t);
        if (e) { eprintf("touch: setting times of '%s': %s\n", p.c_str(), os::errstr(e)); r = 1; }
    }
    return r;
}

DCMD(ln, 8, "make links between files")
{
    bool sym = false, force = false, verbose = false, noderef = false, relative = false;
    std::string target;
    os::Getopt g(argc, argv, "sfvnrt:TiL P", "symbolic=s,force=f,verbose=v,no-dereference=n,relative=r,target-directory:=t");
    int c;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 's': sym = true; break;
            case 'f': force = true; break;
            case 'v': verbose = true; break;
            case 'n': noderef = true; break;
            case 'r': relative = true; sym = true; break;
            case 't': target = g.arg; break;
            case 'T': case 'i': case 'L': case 'P': break;
            default: eprintf("Try 'ln --help' for more information.\n"); return 1;
        }
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) { eprintf("ln: missing file operand\n"); return 1; }
    if (target.empty()) {
        if (ops.size() == 1) target = ".";
        else { target = ops.back(); ops.pop_back(); }
    }
    vfs::Stat tst;
    bool tdir = !noderef ? vfs::isdir(target) : (vfs::lstat(target, &tst) == 0 && tst.isdir());
    if (ops.size() > 1 && !tdir) { eprintf("ln: target '%s' is not a directory\n", target.c_str()); return 1; }
    int r = 0;
    for (auto &s : ops) {
        std::string dst = tdir ? join_path(target, vfs::basename(s)) : target;
        if (!sym) {
            eprintf("ln: failed to create hard link '%s' => '%s': Operation not permitted (the flash filesystems have no hard links; use ln -s)\n", dst.c_str(), s.c_str());
            r = 1;
            continue;
        }
        std::string val = s;
        if (relative) {
            // a path from the link's directory to the target
            std::string a = vfs::abspath(s), d = vfs::dirname(vfs::abspath(dst));
            auto pa = util::split(a, '/'), pd = util::split(d, '/');
            size_t k = 0;
            while (k < pa.size() && k < pd.size() && pa[k] == pd[k]) k++;
            val.clear();
            for (size_t m = k; m < pd.size(); m++) if (!pd[m].empty()) val += "../";
            for (size_t m = k; m < pa.size(); m++) val += pa[m] + (m + 1 < pa.size() ? "/" : "");
            if (val.empty()) val = ".";
        }
        vfs::Stat ls;
        if (vfs::lstat(dst, &ls) == 0) {
            if (!force) { eprintf("ln: failed to create symbolic link '%s': File exists\n", dst.c_str()); r = 1; continue; }
            if (ls.isdir()) { eprintf("ln: '%s': cannot overwrite directory\n", dst.c_str()); r = 1; continue; }
            vfs::unlink(dst);
        }
        int e = vfs::symlink(val, dst);
        if (e) { eprintf("ln: failed to create symbolic link '%s': %s\n", dst.c_str(), os::errstr(e)); r = 1; continue; }
        if (verbose) os::printf("'%s' -> '%s'\n", dst.c_str(), val.c_str());
    }
    return r;
}

// ---------------------------------------------------------------- stat / file
static const char *type_name(const vfs::Stat &st)
{
    switch (st.mode & vfs::T_MASK) {
        case vfs::T_DIR: return "directory";
        case vfs::T_LNK: return "symbolic link";
        case vfs::T_CHR: return "character special file";
        case vfs::T_FIFO: return "fifo";
        default: return st.size ? "regular file" : "regular empty file";
    }
}

DCMD(stat, 8, "display file or file system status")
{
    std::string fmt;
    bool deref = false, terse = false, fs = false;
    os::Getopt g(argc, argv, "c:Ltf", "format:=c,printf:=c,dereference=L,terse=t,file-system=f");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'c') fmt = g.arg;
        else if (c == 'L') deref = true;
        else if (c == 't') terse = true;
        else if (c == 'f') fs = true;
        else return 1;
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) { eprintf("stat: missing operand\nTry 'stat --help' for more information.\n"); return 1; }
    int r = 0;
    for (auto &p : ops) {
        vfs::Stat st;
        int e = deref ? vfs::stat(p, &st) : vfs::lstat(p, &st);
        if (e) { eprintf("stat: cannot statx '%s': %s\n", p.c_str(), os::errstr(e)); r = 1; continue; }
        if (fs) {
            std::string rp = vfs::real_path(p);
            port::FsInfo fi;
            bool sd = !vfs::abspath(p).compare(0, 7, "/mnt/sd") && port::sd_dir();
            port::fs_info(sd ? port::sd_dir() : port::root_dir(), &fi);
            os::printf("  File: \"%s\"\n    ID: %x Namelen: 255     Type: %s\nBlock size: 4096       Fundamental block size: 4096\nBlocks: Total: %-10llu Free: %-10llu Available: %llu\n",
                   p.c_str(), sd ? 0xb301 : 0x1f03, fi.type, (unsigned long long)(fi.total / 4096), (unsigned long long)((fi.total - fi.used) / 4096),
                   (unsigned long long)((fi.total - fi.used) / 4096));
            continue;
        }
        unsigned long long blocks = st.isdir() ? 8 : (st.size + 511) / 512;
        if (!fmt.empty()) {
            std::string o;
            for (size_t i = 0; i < fmt.size(); i++) {
                if (fmt[i] == '\\' && i + 1 < fmt.size()) { o += util::unescape(fmt.substr(i, 2)); i++; continue; }
                if (fmt[i] != '%' || i + 1 >= fmt.size()) { o += fmt[i]; continue; }
                char d = fmt[++i];
                struct tm tm;
                localtime_r(&st.mtime, &tm);
                char tb[64];
                strftime(tb, sizeof tb, "%Y-%m-%d %H:%M:%S.000000000 %z", &tm);
                switch (d) {
                    case 'n': o += p; break;
                    case 'N': o += "'" + p + "'" + (st.islnk() ? " -> '" + st.link + "'" : ""); break;
                    case 's': o += std::to_string(st.size); break;
                    case 'a': o += os::format("%o", st.mode & 07777); break;
                    case 'A': o += vfs::mode_string(st.mode); break;
                    case 'u': o += std::to_string(st.uid); break;
                    case 'U': o += users::uname(st.uid); break;
                    case 'g': o += std::to_string(st.gid); break;
                    case 'G': o += users::gname(st.gid); break;
                    case 'F': o += type_name(st); break;
                    case 'i': o += std::to_string(st.ino); break;
                    case 'h': o += std::to_string(st.nlink); break;
                    case 'b': o += std::to_string(blocks); break;
                    case 'B': o += "512"; break;
                    case 'o': o += "4096"; break;
                    case 'x': case 'y': case 'z': o += tb; break;
                    case 'X': case 'Y': case 'Z': o += std::to_string((long long)st.mtime); break;
                    case 'w': o += "-"; break;
                    case 'W': o += "0"; break;
                    case 'd': o += "31"; break;
                    case 'D': o += "1f"; break;
                    case 'f': o += os::format("%x", st.mode); break;
                    case '%': o += '%'; break;
                    default: o += '%'; o += d;
                }
            }
            os::printf("%s\n", o.c_str());
            continue;
        }
        if (terse) {
            os::printf("%s %llu %llu %x %d %d 1f %llu %d 0 0 %lld %lld %lld 0 4096\n", p.c_str(), (unsigned long long)st.size, blocks, st.mode, st.uid, st.gid,
                   (unsigned long long)st.ino, st.nlink, (long long)st.mtime, (long long)st.mtime, (long long)st.mtime);
            continue;
        }
        struct tm tm;
        localtime_r(&st.mtime, &tm);
        char tb[64];
        strftime(tb, sizeof tb, "%Y-%m-%d %H:%M:%S.000000000 %z", &tm);
        std::string name = st.islnk() ? p + " -> " + st.link : p;
        os::printf("  File: %s\n  Size: %-15llu Blocks: %-10llu IO Block: 4096   %s\n", name.c_str(), (unsigned long long)st.size, blocks, type_name(st));
        os::printf("Device: 1fh/31d\tInode: %-11llu Links: %d\n", (unsigned long long)st.ino, st.nlink);
        os::printf("Access: (%04o/%s)  Uid: (%5d/%8s)   Gid: (%5d/%8s)\n", st.mode & 07777, vfs::mode_string(st.mode).c_str(), st.uid,
               users::uname(st.uid).c_str(), st.gid, users::gname(st.gid).c_str());
        os::printf("Access: %s\nModify: %s\nChange: %s\n Birth: -\n", tb, tb, tb);
    }
    return r;
}

static std::string file_kind(const std::string &path, const vfs::Stat &st, bool mime)
{
    if (st.isdir()) return mime ? "inode/directory; charset=binary" : "directory";
    if (st.islnk()) return mime ? "inode/symlink; charset=binary" : "symbolic link to " + st.link;
    if ((st.mode & vfs::T_MASK) == vfs::T_CHR) return mime ? "inode/chardevice; charset=binary" : "character special";
    os::FileP f;
    if (vfs::open(path, os::RD, &f)) return "cannot open (Permission denied)";
    unsigned char b[512];
    long n = f->read(b, sizeof b);
    if (n <= 0) return mime ? "inode/x-empty; charset=binary" : "empty";
    std::string s((char *)b, n);
    auto has = [&](const char *m, size_t off = 0) { size_t l = strlen(m); return (size_t)n >= off + l && !memcmp(b + off, m, l); };
    if (has("\x7f" "ELF")) return mime ? "application/x-executable; charset=binary" : std::string("ELF ") + (b[4] == 2 ? "64" : "32") + "-bit " + (b[5] == 1 ? "LSB" : "MSB") + " executable";
    if (has("\x89PNG")) {
        if (n >= 24) {
            unsigned w = b[16] << 24 | b[17] << 16 | b[18] << 8 | b[19], h = b[20] << 24 | b[21] << 16 | b[22] << 8 | b[23];
            return mime ? "image/png; charset=binary" : os::format("PNG image data, %u x %u, %d-bit/color %s", w, h, b[24], b[25] == 6 ? "RGBA" : b[25] == 2 ? "RGB" : b[25] == 3 ? "colormap" : "grayscale") + ", non-interlaced";
        }
        return "PNG image data";
    }
    if (has("\xff\xd8\xff")) return mime ? "image/jpeg; charset=binary" : "JPEG image data";
    if (has("GIF87a") || has("GIF89a")) return mime ? "image/gif; charset=binary" : os::format("GIF image data, version %.3s, %u x %u", b + 3, b[6] | b[7] << 8, b[8] | b[9] << 8);
    if (has("BM")) return mime ? "image/bmp; charset=binary" : "PC bitmap";
    if (has("%PDF-")) return mime ? "application/pdf; charset=binary" : "PDF document, version " + s.substr(5, 3);
    if (has("PK\x03\x04")) return mime ? "application/zip; charset=binary" : "Zip archive data";
    if (has("\x1f\x8b")) return mime ? "application/gzip; charset=binary" : "gzip compressed data";
    if (has("BZh")) return mime ? "application/x-bzip2; charset=binary" : "bzip2 compressed data";
    if (has("\xfd" "7zXZ")) return mime ? "application/x-xz; charset=binary" : "XZ compressed data";
    if (has("ustar", 257)) return mime ? "application/x-tar; charset=binary" : "POSIX tar archive";
    if (has("RIFF") && has("WAVE", 8)) {
        if (n >= 36) {
            unsigned ch = b[22], rate = b[24] | b[25] << 8 | b[26] << 16 | b[27] << 24, bits = b[34];
            return mime ? "audio/x-wav; charset=binary" : os::format("RIFF (little-endian) data, WAVE audio, Microsoft PCM, %u bit, %s %u Hz", bits, ch == 1 ? "mono" : "stereo", rate);
        }
        return "RIFF (little-endian) data, WAVE audio";
    }
    if (has("ID3") || (b[0] == 0xff && (b[1] & 0xe0) == 0xe0)) return mime ? "audio/mpeg; charset=binary" : "Audio file with ID3 version 2";
    if (has("OggS")) return mime ? "audio/ogg; charset=binary" : "Ogg data";
    if (has("fLaC")) return mime ? "audio/flac; charset=binary" : "FLAC audio bitstream data";
    if (has("SQLite format 3")) return mime ? "application/vnd.sqlite3; charset=binary" : "SQLite 3.x database";
    if (b[0] == 0xE9 && n > 24 && (path.find("dark116") != std::string::npos || b[1] <= 16)) return mime ? "application/octet-stream; charset=binary" : os::format("ESP32 firmware image, %d segments", b[1]);
    if (has("-----BEGIN ")) {
        size_t e = s.find("-----", 11);
        std::string what = e == std::string::npos ? "" : s.substr(11, e - 11);
        if (what.find("CERTIFICATE") != std::string::npos) return mime ? "text/plain; charset=us-ascii" : "PEM certificate";
        if (what.find("PRIVATE KEY") != std::string::npos) return mime ? "text/plain; charset=us-ascii" : "PEM " + what;
        return "PEM " + what;
    }
    // text?
    bool bin = false, utf8 = false, crlf = false, longl = false;
    int col = 0;
    for (long i = 0; i < n; i++) {
        unsigned char c = b[i];
        if (c == 0) { bin = true; break; }
        if (c < 32 && c != '\n' && c != '\r' && c != '\t' && c != '\f' && c != 27 && c != 8) bin = true;
        if (c >= 0x80) {
            int len = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3 : (c & 0xF8) == 0xF0 ? 4 : 0;
            if (!len) { bin = true; break; }
            bool ok = true;
            for (int k = 1; k < len && i + k < n; k++)
                if ((b[i + k] & 0xC0) != 0x80) ok = false;
            if (!ok) { bin = true; break; }
            utf8 = true;
            i += len - 1;
        }
        if (c == '\r' && i + 1 < n && b[i + 1] == '\n') crlf = true;
        if (c == '\n') col = 0;
        else if (++col > 300) longl = true;
    }
    if (bin) return mime ? "application/octet-stream; charset=binary" : "data";
    std::string enc = utf8 ? "Unicode text, UTF-8 text" : "ASCII text";
    std::string what = enc;
    std::string first = s.substr(0, s.find('\n'));
    if (!first.compare(0, 2, "#!")) {
        std::string interp = first.substr(2);
        bool exe = st.mode & 0111;
        if (interp.find("bash") != std::string::npos) what = "Bourne-Again shell script, " + enc + (exe ? " executable" : "");
        else if (interp.find("python") != std::string::npos) what = "Python script, " + enc + (exe ? " executable" : "");
        else if (interp.find("/sh") != std::string::npos) what = "POSIX shell script, " + enc + (exe ? " executable" : "");
        else if (interp.find("awk") != std::string::npos) what = "awk or perl script, " + enc + (exe ? " executable" : "");
        else what = "script, " + enc + (exe ? " executable" : "");
    } else if (s.find("<!DOCTYPE html") != std::string::npos || s.find("<html") != std::string::npos) what = "HTML document, " + enc;
    else if (!s.compare(0, 5, "<?xml")) what = "XML 1.0 document, " + enc;
    else if ((s[0] == '{' || s[0] == '[') && (s.find('"') != std::string::npos)) what = "JSON text data";
    else if (path.size() > 3 && util::ends_with(path, ".py")) what = "Python script, " + enc;
    else if (util::ends_with(path, ".c") || util::ends_with(path, ".h")) what = "C source, " + enc;
    if (longl) what += ", with very long lines";
    if (crlf) what += ", with CRLF line terminators";
    if (mime) return std::string(util::ends_with(path, ".html") ? "text/html" : "text/plain") + "; charset=" + (utf8 ? "utf-8" : "us-ascii");
    return what;
}

DCMD(file, 8, "determine file type")
{
    bool brief = false, mime = false, deref = false;
    os::Getopt g(argc, argv, "bihL", "brief=b,mime=i,mime-type=i,dereference=L");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'b') brief = true;
        else if (c == 'i') mime = true;
        else if (c == 'L') deref = true;
        else if (c == 'h') deref = false;
        else return 1;
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) { eprintf("Usage: file [-bchikLlNnprsSvzZ0] [file ...]\n"); return 1; }
    size_t w = 0;
    for (auto &o : ops) w = std::max(w, o.size());
    for (auto &p : ops) {
        vfs::Stat st;
        int e = deref ? vfs::stat(p, &st) : vfs::lstat(p, &st);
        std::string k = e ? os::format("cannot open `%s' (%s)", p.c_str(), os::errstr(e)) : file_kind(p, st, mime);
        if (brief) os::printf("%s\n", k.c_str());
        else os::printf("%s:%s %s\n", p.c_str(), std::string(w - p.size(), ' ').c_str(), k.c_str());
    }
    return 0;
}

// ---------------------------------------------------------------- du / df
DCMD(du, 10, "estimate file space usage")
{
    bool sum = false, human = false, all = false, total = false, apparent = false, bytes = false, kilo = true, mega = false, one_fs = false;
    long long maxd = -1;
    os::Getopt g(argc, argv, "shacd:bkmxL", "summarize=s,human-readable=h,all=a,total=c,max-depth:=d,bytes=b,apparent-size=#300,one-file-system=x,dereference=L");
    int c;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 's': sum = true; break;
            case 'h': human = true; break;
            case 'a': all = true; break;
            case 'c': total = true; break;
            case 'd': util::to_long(g.arg, &maxd); break;
            case 'b': bytes = true; apparent = true; break;
            case 'k': kilo = true; break;
            case 'm': mega = true; break;
            case 'x': one_fs = true; break;
            case 'L': break;
            case 300: apparent = true; break;
            default: return 1;
        }
    }
    (void)kilo;
    (void)one_fs;
    if (sum) maxd = 0;
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) ops.push_back(".");
    auto show = [&](uint64_t b, const std::string &p) {
        std::string s = human ? os::human(b) : bytes ? std::to_string(b) : mega ? std::to_string((b + (1 << 20) - 1) >> 20) : std::to_string((b + 1023) / 1024);
        os::printf("%s\t%s\n", s.c_str(), p.c_str());
    };
    auto usage_of = [&](const vfs::Stat &st) -> uint64_t {
        if (apparent) return st.size;
        if (st.isdir()) return 4096;
        return (st.size + 4095) / 4096 * 4096;   // LittleFS/FAT allocate in 4 KiB blocks
    };
    uint64_t grand = 0;
    int r = 0;
    std::function<uint64_t(const std::string &, int)> rec = [&](const std::string &p, int depth) -> uint64_t {
        vfs::Stat st;
        if (vfs::lstat(p, &st)) { eprintf("du: cannot access '%s': No such file or directory\n", p.c_str()); r = 1; return 0; }
        uint64_t s = usage_of(st);
        if (st.isdir()) {
            std::vector<std::string> names;
            int e = vfs::list(p, names);
            if (e) { eprintf("du: cannot read directory '%s': %s\n", p.c_str(), os::errstr(e)); r = 1; }
            for (auto &n : names) {
                if (stop()) return s;
                s += rec(join_path(p, n), depth + 1);
            }
            if (maxd < 0 || depth <= maxd) show(s, p);
        } else if ((all || depth == 0) && (maxd < 0 || depth <= maxd)) show(s, p);
        return s;
    };
    for (auto &p : ops) grand += rec(p, 0);
    if (total) show(grand, "total");
    return r;
}

DCMD(df, 8, "report file system space usage")
{
    bool human = false, type = false, si = false, all = false, inodes = false;
    os::Getopt g(argc, argv, "hTHakmi", "human-readable=h,print-type=T,si=H,all=a,inodes=i");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'h') human = true;
        else if (c == 'T') type = true;
        else if (c == 'H') { human = true; si = true; }
        else if (c == 'a') all = true;
        else if (c == 'i') inodes = true;
        else if (c == 'k' || c == 'm') {}
        else return 1;
    }
    (void)si;
    (void)inodes;
    struct Row { std::string dev, type, size, used, avail, pct, mnt; };
    std::vector<Row> rows;
    for (auto &m : vfs::mounts()) {
        port::FsInfo fi;
        bool real = !m.real.empty();
        if (!real && !all && m.type != "devtmpfs") continue;
        uint64_t tot = 0, used = 0;
        if (real && port::fs_info(m.real.c_str(), &fi)) { tot = fi.total; used = fi.used; }
        if (!real && !all) continue;
        uint64_t avail = tot > used ? tot - used : 0;
        auto f = [&](uint64_t v) { return human ? os::human(v) : std::to_string(v / 1024); };
        std::string pct = tot ? std::to_string((int)((used * 100 + tot - 1) / tot)) + "%" : "-";
        rows.push_back({m.dev, m.type, f(tot), f(used), f(avail), pct, m.dir});
    }
    if (!g.ind || g.ind < argc) {
        // df FILE: only the filesystems holding those files
        std::vector<Row> keep;
        for (int i = g.ind; i < argc; i++) {
            std::string ap = vfs::abspath(argv[i]);
            const Row *best = nullptr;
            for (auto &rw : rows)
                if (!ap.compare(0, rw.mnt.size(), rw.mnt) && (!best || rw.mnt.size() > best->mnt.size())) best = &rw;
            if (best) keep.push_back(*best);
        }
        if (g.ind < argc) rows = keep;
    }
    size_t wd = 10;
    for (auto &rw : rows) wd = std::max(wd, rw.dev.size());
    std::string o = os::format("%-*s ", (int)wd, "Filesystem");
    if (type) o += "Type     ";
    o += human ? " Size  Used Avail Use% Mounted on\n" : "1K-blocks    Used Available Use% Mounted on\n";
    for (auto &rw : rows) {
        o += os::format("%-*s ", (int)wd, rw.dev.c_str());
        if (type) o += os::format("%-8s ", rw.type.c_str());
        if (human) o += os::format("%5s %5s %5s %4s %s\n", rw.size.c_str(), rw.used.c_str(), rw.avail.c_str(), rw.pct.c_str(), rw.mnt.c_str());
        else o += os::format("%9s %7s %9s %4s %s\n", rw.size.c_str(), rw.used.c_str(), rw.avail.c_str(), rw.pct.c_str(), rw.mnt.c_str());
    }
    out(o);
    return 0;
}

// ---------------------------------------------------------------- permissions
DCMD(chmod, 8, "change file mode bits")
{
    bool rec = false, verbose = false, changes = false, quiet = false;
    std::string ref;
    int i = 1;
    for (; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-R" || a == "--recursive") rec = true;
        else if (a == "-v" || a == "--verbose") verbose = true;
        else if (a == "-c" || a == "--changes") changes = true;
        else if (a == "-f" || a == "--silent" || a == "--quiet") quiet = true;
        else if (!a.compare(0, 12, "--reference=")) ref = a.substr(12);
        else if (a == "--") { i++; break; }
        else if (a.size() > 1 && a[0] == '-' && a.find_first_not_of("rwxXstugoa", 1) != std::string::npos) { eprintf("chmod: invalid option -- '%s'\n", a.c_str() + 1); return 1; }
        else break;
    }
    std::string mode;
    if (ref.empty()) {
        if (i >= argc) { eprintf("chmod: missing operand\n"); return 1; }
        mode = argv[i++];
    }
    if (i >= argc) { eprintf("chmod: missing operand after '%s'\n", mode.c_str()); return 1; }
    unsigned refmode = 0;
    if (!ref.empty()) {
        vfs::Stat st;
        if (vfs::stat(ref, &st)) { eprintf("chmod: failed to get attributes of '%s': No such file or directory\n", ref.c_str()); return 1; }
        refmode = st.mode & 07777;
    }
    int r = 0;
    auto apply = [&](const std::string &p, const vfs::Stat &st) {
        if (st.islnk()) return;
        unsigned nm;
        if (!ref.empty()) nm = refmode;
        else if (!parse_mode(mode, st.mode & 07777, st.isdir(), &nm, os::self()->umask)) { eprintf("chmod: invalid mode: '%s'\n", mode.c_str()); r = 1; return; }
        int e = vfs::chmod(p, nm);
        if (e) { if (!quiet) eprintf("chmod: changing permissions of '%s': %s\n", p.c_str(), os::errstr(e)); r = 1; return; }
        if (verbose || (changes && nm != (st.mode & 07777)))
            os::printf("mode of '%s' changed from %04o (%s) to %04o (%s)\n", p.c_str(), st.mode & 07777, vfs::mode_string(st.mode).substr(1).c_str(), nm,
                   vfs::mode_string((st.mode & vfs::T_MASK) | nm).substr(1).c_str());
        else if (verbose) os::printf("mode of '%s' retained as %04o\n", p.c_str(), nm);
    };
    for (; i < argc; i++) {
        vfs::Stat st;
        int e = vfs::stat(argv[i], &st);
        if (e) { if (!quiet) eprintf("chmod: cannot access '%s': %s\n", argv[i], os::errstr(e)); r = 1; continue; }
        if (rec) walk(argv[i], [&](const std::string &p, const vfs::Stat &s, int) { apply(p, s); return true; });
        else apply(argv[i], st);
        if (r == 1 && mode.size() && !parse_mode(mode, 0, false, &st.mode, 0)) return 1;
    }
    return r;
}

static bool parse_owner(const std::string &spec, int *uid, int *gid, bool group_only)
{
    *uid = -1, *gid = -1;
    if (group_only) {
        *gid = users::parse_gid(spec);
        return *gid >= 0;
    }
    size_t sep = spec.find_first_of(":.");
    std::string u = spec.substr(0, sep), g = sep == std::string::npos ? "" : spec.substr(sep + 1);
    if (!u.empty()) {
        *uid = users::parse_uid(u);
        if (*uid < 0) return false;
        if (sep != std::string::npos && g.empty()) {
            users::User usr;
            if (users::by_uid(*uid, &usr)) *gid = usr.gid;
        }
    }
    if (!g.empty()) {
        *gid = users::parse_gid(g);
        if (*gid < 0) return false;
    }
    return true;
}

static int chown_impl(int argc, char **argv, bool group_only)
{
    const char *name = group_only ? "chgrp" : "chown";
    bool rec = false, verbose = false, changes = false, quiet = false, noderef = false;
    std::string ref;
    int i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        std::string a = argv[i];
        if (a == "--") { i++; break; }
        if (!a.compare(0, 12, "--reference=")) { ref = a.substr(12); continue; }
        if (a == "--recursive") { rec = true; continue; }
        if (a == "--verbose") { verbose = true; continue; }
        if (a == "--changes") { changes = true; continue; }
        if (a == "--no-dereference") { noderef = true; continue; }
        if (a == "--dereference") continue;
        for (size_t k = 1; k < a.size(); k++) {
            if (a[k] == 'R') rec = true;
            else if (a[k] == 'v') verbose = true;
            else if (a[k] == 'c') changes = true;
            else if (a[k] == 'f') quiet = true;
            else if (a[k] == 'h') noderef = true;
            else if (a[k] == 'H' || a[k] == 'L' || a[k] == 'P') {}
            else { eprintf("%s: invalid option -- '%c'\n", name, a[k]); return 1; }
        }
    }
    (void)noderef;
    int uid = -1, gid = -1;
    std::string spec;
    if (!ref.empty()) {
        vfs::Stat st;
        if (vfs::stat(ref, &st)) { eprintf("%s: failed to get attributes of '%s': No such file or directory\n", name, ref.c_str()); return 1; }
        uid = group_only ? -1 : st.uid;
        gid = st.gid;
    } else {
        if (i >= argc) { eprintf("%s: missing operand\n", name); return 1; }
        spec = argv[i++];
        if (!parse_owner(spec, &uid, &gid, group_only)) {
            if (group_only) eprintf("chgrp: invalid group: '%s'\n", spec.c_str());
            else eprintf("chown: invalid %s: '%s'\n", spec.find(':') != std::string::npos ? "spec" : "user", spec.c_str());
            return 1;
        }
    }
    if (i >= argc) { eprintf("%s: missing operand after '%s'\n", name, spec.c_str()); return 1; }
    int r = 0;
    auto apply = [&](const std::string &p, const vfs::Stat &st) {
        int e = vfs::chown(p, uid, gid);
        if (e) {
            if (!quiet) eprintf("%s: changing %s of '%s': %s\n", name, group_only || uid < 0 ? "group" : "ownership", p.c_str(), os::errstr(e));
            r = 1;
            return;
        }
        int nu = uid < 0 ? st.uid : uid, ng = gid < 0 ? st.gid : gid;
        bool changed = nu != st.uid || ng != st.gid;
        if (verbose || (changes && changed)) {
            if (changed) os::printf("changed ownership of '%s' from %s:%s to %s:%s\n", p.c_str(), users::uname(st.uid).c_str(), users::gname(st.gid).c_str(), users::uname(nu).c_str(), users::gname(ng).c_str());
            else os::printf("ownership of '%s' retained as %s:%s\n", p.c_str(), users::uname(nu).c_str(), users::gname(ng).c_str());
        }
    };
    for (; i < argc; i++) {
        vfs::Stat st;
        int e = vfs::stat(argv[i], &st);
        if (e) { if (!quiet) eprintf("%s: cannot access '%s': %s\n", name, argv[i], os::errstr(e)); r = 1; continue; }
        if (rec) walk(argv[i], [&](const std::string &p, const vfs::Stat &s, int) { if (!s.islnk()) apply(p, s); return true; });
        else apply(argv[i], st);
    }
    return r;
}
DCMD(chown, 8, "change file owner and group") { return chown_impl(argc, argv, false); }
DCMD(chgrp, 8, "change group ownership") { return chown_impl(argc, argv, true); }

// ---------------------------------------------------------------- find
namespace {
struct FNode {
    enum K { AND, OR, NOT, TEST } k;
    std::string op, arg, arg2;
    std::vector<std::string> exec;
    bool exec_plus = false, execdir = false, ok_prompt = false;
    std::unique_ptr<FNode> a, b;
    util::Regex re;
    long long num = 0;
    char cmp = 0;   // '+', '-', or 0
    time_t ref = 0;
};

struct Find {
    std::vector<std::string> args;
    size_t i = 0;
    std::string err;
    int maxdepth = -1, mindepth = 0;
    bool depth_first = false, has_action = false, follow = false;
    int ret = 0;
    std::vector<std::pair<FNode *, std::vector<std::string>>> plus_batches;
    time_t now = time(nullptr);
    bool pruned = false;

    std::unique_ptr<FNode> parse_or()
    {
        auto l = parse_and();
        if (!l) return nullptr;
        while (i < args.size() && (args[i] == "-o" || args[i] == "-or")) {
            i++;
            auto r = parse_and();
            if (!r) return nullptr;
            auto n = std::make_unique<FNode>();
            n->k = FNode::OR;
            n->a = std::move(l);
            n->b = std::move(r);
            l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<FNode> parse_and()
    {
        auto l = parse_not();
        if (!l) return nullptr;
        while (i < args.size() && args[i] != "-o" && args[i] != "-or" && args[i] != ")") {
            if (args[i] == "-a" || args[i] == "-and") i++;
            auto r = parse_not();
            if (!r) return nullptr;
            auto n = std::make_unique<FNode>();
            n->k = FNode::AND;
            n->a = std::move(l);
            n->b = std::move(r);
            l = std::move(n);
        }
        return l;
    }
    std::unique_ptr<FNode> parse_not()
    {
        if (i < args.size() && (args[i] == "!" || args[i] == "-not")) {
            i++;
            auto x = parse_not();
            if (!x) return nullptr;
            auto n = std::make_unique<FNode>();
            n->k = FNode::NOT;
            n->a = std::move(x);
            return n;
        }
        return parse_prim();
    }
    std::unique_ptr<FNode> parse_prim()
    {
        if (i >= args.size()) { err = "expected an expression"; return nullptr; }
        std::string op = args[i++];
        if (op == "(") {
            auto e = parse_or();
            if (!e) return nullptr;
            if (i >= args.size() || args[i] != ")") { err = "invalid expression; I was expecting to find a ')' somewhere but did not see one."; return nullptr; }
            i++;
            return e;
        }
        auto n = std::make_unique<FNode>();
        n->k = FNode::TEST;
        n->op = op;
        auto need = [&]() -> bool {
            if (i >= args.size()) { err = "missing argument to `" + op + "'"; return false; }
            n->arg = args[i++];
            return true;
        };
        if (op == "-name" || op == "-iname" || op == "-path" || op == "-ipath" || op == "-wholename" || op == "-lname" || op == "-user" || op == "-group" ||
            op == "-newer" || op == "-samefile" || op == "-fprint" || op == "-printf" || op == "-type" || op == "-xtype") {
            if (!need()) return nullptr;
            if (op == "-newer") {
                vfs::Stat st;
                if (vfs::stat(n->arg, &st)) { err = "'" + n->arg + "': No such file or directory"; return nullptr; }
                n->ref = st.mtime;
            }
            if (op == "-printf") has_action = true;
            if (op == "-user" && users::parse_uid(n->arg) < 0) { err = "'" + n->arg + "' is not the name of a known user"; return nullptr; }
            if (op == "-group" && users::parse_gid(n->arg) < 0) { err = "'" + n->arg + "' is not the name of an existing group"; return nullptr; }
        } else if (op == "-regex" || op == "-iregex") {
            if (!need()) return nullptr;
            std::string e;
            if (!n->re.compile("^(" + n->arg + ")$", util::RE_EXTENDED | (op == "-iregex" ? util::RE_ICASE : 0), &e)) { err = "invalid regex: " + e; return nullptr; }
        } else if (op == "-size" || op == "-mtime" || op == "-mmin" || op == "-atime" || op == "-ctime" || op == "-amin" || op == "-cmin" || op == "-uid" ||
                   op == "-gid" || op == "-links" || op == "-inum") {
            if (!need()) return nullptr;
            std::string v = n->arg;
            if (!v.empty() && (v[0] == '+' || v[0] == '-')) { n->cmp = v[0]; v = v.substr(1); }
            if (op == "-size") {
                char unit = v.empty() ? 'b' : v.back();
                long long mul = 512;
                if (isalpha((unsigned char)unit)) {
                    v.pop_back();
                    mul = unit == 'c' ? 1 : unit == 'w' ? 2 : unit == 'k' ? 1024 : unit == 'M' ? 1048576 : unit == 'G' ? 1073741824LL : 512;
                }
                if (!util::to_long(v, &n->num)) { err = "invalid argument `" + n->arg + "' to `-size'"; return nullptr; }
                n->arg2 = std::to_string(mul);
            } else if (!util::to_long(v, &n->num)) { err = "invalid argument `" + n->arg + "' to `" + op + "'"; return nullptr; }
        } else if (op == "-perm") {
            if (!need()) return nullptr;
            std::string v = n->arg;
            if (!v.empty() && (v[0] == '-' || v[0] == '/')) { n->cmp = v[0]; v = v.substr(1); }
            unsigned m;
            if (!parse_mode(v, 0, false, &m, 0)) { err = "invalid mode `" + n->arg + "'"; return nullptr; }
            n->num = m;
        } else if (op == "-maxdepth" || op == "-mindepth") {
            if (!need()) return nullptr;
            long long d;
            if (!util::to_long(n->arg, &d) || d < 0) { err = "Expected a positive decimal integer argument to " + op + ", but got `" + n->arg + "'"; return nullptr; }
            if (op == "-maxdepth") maxdepth = (int)d; else mindepth = (int)d;
            n->op = "-true";
        } else if (op == "-exec" || op == "-execdir" || op == "-ok" || op == "-okdir") {
            n->execdir = op == "-execdir" || op == "-okdir";
            n->ok_prompt = op == "-ok" || op == "-okdir";
            while (i < args.size() && args[i] != ";" && !(args[i] == "+" && !n->exec.empty() && n->exec.back() == "{}")) n->exec.push_back(args[i++]);
            if (i >= args.size()) { err = "missing argument to `" + op + "'"; return nullptr; }
            n->exec_plus = args[i] == "+";
            i++;
            if (n->exec.empty()) { err = "missing argument to `" + op + "'"; return nullptr; }
            has_action = true;
        } else if (op == "-print" || op == "-print0" || op == "-ls" || op == "-delete" || op == "-quit") {
            has_action = true;
            if (op == "-delete") depth_first = true;
        } else if (op == "-depth" || op == "-d") { depth_first = true; n->op = "-true"; }
        else if (op == "-follow" || op == "-L") { follow = true; n->op = "-true"; }
        else if (op == "-xdev" || op == "-mount" || op == "-noleaf" || op == "-daystart") { n->op = "-true"; }
        else if (op == "-prune" || op == "-true" || op == "-false" || op == "-empty" || op == "-readable" || op == "-writable" || op == "-executable" ||
                 op == "-nouser" || op == "-nogroup") {
        } else { err = "unknown predicate `" + op + "'"; return nullptr; }
        return n;
    }

    static std::string fbase(const std::string &p)
    {
        if (p == "/") return "/";
        return vfs::basename(p);
    }

    bool type_match(const std::string &t, const vfs::Stat &st)
    {
        for (char c : t) {
            if (c == ',') continue;
            unsigned m = st.mode & vfs::T_MASK;
            if ((c == 'f' && m == vfs::T_FILE) || (c == 'd' && m == vfs::T_DIR) || (c == 'l' && m == vfs::T_LNK) || (c == 'c' && m == vfs::T_CHR) || (c == 'p' && m == vfs::T_FIFO))
                return true;
        }
        return false;
    }

    static bool cmpnum(char cmp, long long v, long long want) { return cmp == '+' ? v > want : cmp == '-' ? v < want : v == want; }

    std::string printf_fmt(const std::string &f, const std::string &p, const vfs::Stat &st, int depth, const std::string &start)
    {
        std::string o;
        for (size_t k = 0; k < f.size(); k++) {
            if (f[k] == '\\' && k + 1 < f.size()) { o += util::unescape(f.substr(k, 2)); k++; continue; }
            if (f[k] != '%' || k + 1 >= f.size()) { o += f[k]; continue; }
            char d = f[++k];
            struct tm tm;
            localtime_r(&st.mtime, &tm);
            char tb[64];
            switch (d) {
                case 'p': o += p; break;
                case 'f': o += fbase(p); break;
                case 'h': { std::string dn = vfs::dirname(p); o += dn; break; }
                case 'P': o += p.size() > start.size() ? p.substr(start.size() + (start.back() == '/' ? 0 : 1)) : ""; break;
                case 's': o += std::to_string(st.size); break;
                case 'k': o += std::to_string((st.size + 1023) / 1024); break;
                case 'm': o += os::format("%o", st.mode & 07777); break;
                case 'M': o += vfs::mode_string(st.mode); break;
                case 'u': o += users::uname(st.uid); break;
                case 'U': o += std::to_string(st.uid); break;
                case 'g': o += users::gname(st.gid); break;
                case 'G': o += std::to_string(st.gid); break;
                case 'd': o += std::to_string(depth); break;
                case 'i': o += std::to_string(st.ino); break;
                case 'l': o += st.link; break;
                case 'y': o += vfs::type_char(st.mode) == "-" ? "f" : vfs::type_char(st.mode); break;
                case 't': strftime(tb, sizeof tb, "%a %b %e %H:%M:%S %Y", &tm); o += tb; break;
                case 'T':
                    if (k + 1 < f.size()) {
                        char fc[3] = {'%', f[++k], 0};
                        if (fc[1] == '@') o += std::to_string((long long)st.mtime);
                        else { strftime(tb, sizeof tb, fc, &tm); o += tb; }
                    }
                    break;
                case '%': o += '%'; break;
                default: o += '%'; o += d;
            }
        }
        return o;
    }

    bool run_exec(FNode *n, const std::string &p)
    {
        std::vector<std::string> v;
        std::string file = n->execdir ? "./" + fbase(p) : p;
        for (auto &a : n->exec) {
            std::string s = a;
            size_t q = 0;
            while ((q = s.find("{}", q)) != std::string::npos) { s.replace(q, 2, file); q += file.size(); }
            v.push_back(s);
        }
        if (n->ok_prompt && !ask(os::format("< %s ... %s > ? ", n->exec[0].c_str(), p.c_str()).c_str())) return false;
        std::string savecwd = os::self()->cwd;
        if (n->execdir) vfs::chdir(vfs::dirname(p));
        int r = sh::run_program(v);
        if (n->execdir) os::self()->cwd = savecwd;
        return r == 0;
    }

    bool eval(FNode *n, const std::string &p, const vfs::Stat &st, int depth, const std::string &start)
    {
        switch (n->k) {
            case FNode::AND: return eval(n->a.get(), p, st, depth, start) && eval(n->b.get(), p, st, depth, start);
            case FNode::OR: return eval(n->a.get(), p, st, depth, start) || eval(n->b.get(), p, st, depth, start);
            case FNode::NOT: return !eval(n->a.get(), p, st, depth, start);
            default: break;
        }
        const std::string &op = n->op;
        if (op == "-true") return true;
        if (op == "-false") return false;
        if (op == "-name") return util::fnmatch(n->arg.c_str(), fbase(p).c_str());
        if (op == "-iname") return util::fnmatch(n->arg.c_str(), fbase(p).c_str(), util::FNM_CASEFOLD_);
        if (op == "-path" || op == "-wholename") return util::fnmatch(n->arg.c_str(), p.c_str());
        if (op == "-ipath") return util::fnmatch(n->arg.c_str(), p.c_str(), util::FNM_CASEFOLD_);
        if (op == "-lname") return st.islnk() && util::fnmatch(n->arg.c_str(), st.link.c_str());
        if (op == "-regex" || op == "-iregex") return n->re.search(p);
        if (op == "-type") return type_match(n->arg, st);
        if (op == "-xtype") { vfs::Stat t; return vfs::stat(p, &t) == 0 ? type_match(n->arg, t) : type_match(n->arg, st); }
        if (op == "-size") {
            long long unit = atoll(n->arg2.c_str());
            long long v = ((long long)st.size + unit - 1) / unit;
            return cmpnum(n->cmp, v, n->num);
        }
        if (op == "-mtime" || op == "-atime" || op == "-ctime") return cmpnum(n->cmp, (long long)(now - st.mtime) / 86400, n->num);
        if (op == "-mmin" || op == "-amin" || op == "-cmin") return cmpnum(n->cmp, (long long)(now - st.mtime + 59) / 60, n->num);
        if (op == "-newer") return st.mtime > n->ref;
        if (op == "-user") return st.uid == users::parse_uid(n->arg);
        if (op == "-group") return st.gid == users::parse_gid(n->arg);
        if (op == "-uid") return cmpnum(n->cmp, st.uid, n->num);
        if (op == "-gid") return cmpnum(n->cmp, st.gid, n->num);
        if (op == "-links") return cmpnum(n->cmp, st.nlink, n->num);
        if (op == "-inum") return cmpnum(n->cmp, (long long)st.ino, n->num);
        if (op == "-nouser") { users::User u; return !users::by_uid(st.uid, &u); }
        if (op == "-nogroup") { users::Group g; return !users::group_by_gid(st.gid, &g); }
        if (op == "-perm") {
            unsigned m = st.mode & 07777, w = (unsigned)n->num;
            if (n->cmp == '-') return (m & w) == w;
            if (n->cmp == '/') return w == 0 || (m & w) != 0;
            return m == w;
        }
        if (op == "-empty") {
            if (st.isdir()) { std::vector<std::string> k; return vfs::list(p, k) == 0 && k.empty(); }
            return st.isreg() && st.size == 0;
        }
        if (op == "-readable") return vfs::access(p, vfs::R_OK_) == 0;
        if (op == "-writable") return vfs::access(p, vfs::W_OK_) == 0;
        if (op == "-executable") return vfs::access(p, vfs::X_OK_) == 0;
        if (op == "-samefile") { vfs::Stat o; return vfs::stat(n->arg, &o) == 0 && o.ino == st.ino; }
        if (op == "-prune") { pruned = true; return true; }
        if (op == "-print") { os::printf("%s\n", p.c_str()); return true; }
        if (op == "-print0") { out(p); os::outc(0); return true; }
        if (op == "-fprint") { vfs::write_file(n->arg, p + "\n", true); return true; }
        if (op == "-printf") { out(printf_fmt(n->arg, p, st, depth, start)); return true; }
        if (op == "-ls") {
            os::printf("%8llu %6llu %s %3d %-8s %-8s %8llu %s %s%s\n", (unsigned long long)st.ino, (unsigned long long)((st.size + 1023) / 1024),
                   vfs::mode_string(st.mode).c_str(), st.nlink, users::uname(st.uid).c_str(), users::gname(st.gid).c_str(), (unsigned long long)st.size,
                   fmt_time(st.mtime, true).c_str(), p.c_str(), st.islnk() ? (" -> " + st.link).c_str() : "");
            return true;
        }
        if (op == "-delete") {
            int e = st.isdir() ? vfs::rmdir(p) : vfs::unlink(p);
            if (e) { eprintf("find: cannot delete '%s': %s\n", p.c_str(), os::errstr(e)); ret = 1; return false; }
            return true;
        }
        if (op == "-quit") { os::self()->sigpend |= 0; quit = true; return true; }
        if (op == "-exec" || op == "-execdir" || op == "-ok" || op == "-okdir") {
            if (n->exec_plus) {
                for (auto &b : plus_batches)
                    if (b.first == n) { b.second.push_back(p); return true; }
                plus_batches.push_back({n, {p}});
                return true;
            }
            return run_exec(n, p);
        }
        return false;
    }
    bool quit = false;

    void visit(FNode *expr, const std::string &p, int depth, const std::string &start)
    {
        if (quit || stop()) return;
        vfs::Stat st;
        int e = (follow || depth == 0) ? vfs::stat(p, &st) : vfs::lstat(p, &st);
        if (e && depth == 0) e = vfs::lstat(p, &st);
        if (e) { eprintf("find: '%s': %s\n", p.c_str(), os::errstr(e)); ret = 1; return; }
        pruned = false;
        bool in_range = depth >= mindepth && (maxdepth < 0 || depth <= maxdepth);
        if (!depth_first && in_range) {
            bool r = expr ? eval(expr, p, st, depth, start) : true;
            if (r && !has_action) os::printf("%s\n", p.c_str());
        }
        bool skip = pruned && !depth_first;
        if (st.isdir() && !skip && (maxdepth < 0 || depth < maxdepth)) {
            std::vector<std::string> names;
            int le = vfs::list(p, names);
            if (le) { eprintf("find: '%s': %s\n", p.c_str(), os::errstr(le)); ret = 1; }
            for (auto &n : names) {
                visit(expr, join_path(p, n), depth + 1, start);
                if (quit) return;
            }
        }
        if (depth_first && in_range) {
            bool r = expr ? eval(expr, p, st, depth, start) : true;
            if (r && !has_action) os::printf("%s\n", p.c_str());
        }
    }
};
}  // namespace

DCMD(find, 16, "search for files in a directory hierarchy")
{
    Find f;
    int i = 1;
    std::vector<std::string> starts;
    while (i < argc && (!strcmp(argv[i], "-L") || !strcmp(argv[i], "-H") || !strcmp(argv[i], "-P"))) {
        if (!strcmp(argv[i], "-L")) f.follow = true;
        i++;
    }
    for (; i < argc; i++) {
        std::string a = argv[i];
        if (a[0] == '-' || a == "!" || a == "(") break;
        starts.push_back(a);
    }
    if (starts.empty()) starts.push_back(".");
    for (; i < argc; i++) f.args.push_back(argv[i]);
    std::unique_ptr<FNode> expr;
    if (!f.args.empty()) {
        expr = f.parse_or();
        if (!expr || f.i < f.args.size()) {
            if (f.err.empty()) f.err = "paths must precede expression: `" + f.args[f.i] + "'";
            eprintf("find: %s\n", f.err.c_str());
            return 1;
        }
    }
    for (auto &s : starts) f.visit(expr.get(), s, 0, s);
    for (auto &b : f.plus_batches) {
        std::vector<std::string> v;
        for (auto &a : b.first->exec) {
            if (a == "{}") v.insert(v.end(), b.second.begin(), b.second.end());
            else v.push_back(a);
        }
        if (sh::run_program(v)) f.ret = 1;
    }
    return f.ret;
}

DCMD(tree, 12, "list contents of directories in a tree-like format")
{
    bool all = false, dirsonly = false, full = false, color = os::isatty(1), noreport = false, size = false, human = false, perms = false, fsort = false;
    long long level = -1;
    std::string ignore, pattern;
    os::Getopt g(argc, argv, "adfL:CnI:P:shpFi", "noreport=#300,dirsfirst=#301");
    int c;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 'a': all = true; break;
            case 'd': dirsonly = true; break;
            case 'f': full = true; break;
            case 'L': util::to_long(g.arg, &level); break;
            case 'C': color = true; break;
            case 'n': color = false; break;
            case 'I': ignore = g.arg; break;
            case 'P': pattern = g.arg; break;
            case 's': size = true; break;
            case 'h': human = size = true; break;
            case 'p': perms = true; break;
            case 'F': case 'i': break;
            case 300: noreport = true; break;
            case 301: fsort = true; break;
            default: return 1;
        }
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) ops.push_back(".");
    int ndirs = 0, nfiles = 0;
    Ls l;
    l.color = color;
    std::function<void(const std::string &, const std::string &, int)> rec = [&](const std::string &dir, const std::string &prefix, int depth) {
        if (level >= 0 && depth >= level) return;
        std::vector<std::string> names;
        if (vfs::list(dir, names)) return;
        std::vector<LsEnt> v;
        for (auto &n : names) {
            if (n[0] == '.' && !all) continue;
            if (!ignore.empty() && util::fnmatch(ignore.c_str(), n.c_str())) continue;
            LsEnt e = l.make(join_path(dir, n), n);
            if (!e.ok) continue;
            if (dirsonly && !e.st.isdir()) continue;
            if (!pattern.empty() && !e.st.isdir() && !util::fnmatch(pattern.c_str(), n.c_str())) continue;
            v.push_back(e);
        }
        if (fsort) std::stable_sort(v.begin(), v.end(), [](const LsEnt &a, const LsEnt &b) { return a.st.isdir() > b.st.isdir(); });
        for (size_t k = 0; k < v.size(); k++) {
            bool last = k + 1 == v.size();
            LsEnt &e = v[k];
            std::string info;
            if (perms || size) {
                info = "[";
                if (perms) info += vfs::mode_string(e.st.mode);
                if (size) info += (perms ? " " : "") + os::format("%*s", human ? 4 : 11, human ? os::human(e.st.size).c_str() : std::to_string(e.st.size).c_str());
                info += "]  ";
            }
            LsEnt shown = e;
            if (full) shown.name = e.path;
            std::string line = prefix + (last ? "└── " : "├── ") + info + l.display(shown);
            if (e.st.islnk()) line += " -> " + e.st.link;
            os::printf("%s\n", line.c_str());
            if (e.st.isdir() && !e.st.islnk()) {
                ndirs++;
                rec(e.path, prefix + (last ? "    " : "│   "), depth + 1);
            } else nfiles++;
            if (stop()) return;
        }
    };
    for (auto &o : ops) {
        LsEnt root = l.make(o, o);
        if (!root.ok) { os::printf("%s  [error opening dir]\n", o.c_str()); continue; }
        os::printf("%s\n", l.display(root).c_str());
        rec(o, "", 0);
    }
    if (!noreport) os::printf("\n%d director%s%s\n", ndirs, ndirs == 1 ? "y" : "ies", dirsonly ? "" : os::format(", %d file%s", nfiles, nfiles == 1 ? "" : "s").c_str());
    return 0;
}

DCMD(mktemp, 6, "create a temporary file or directory")
{
    bool dir = false, dry = false, quiet = false, tmpdir = false;
    std::string base;
    os::Getopt g(argc, argv, "dup:qt", "directory=d,dry-run=u,tmpdir::=p,quiet=q");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'd') dir = true;
        else if (c == 'u') dry = true;
        else if (c == 'p') { base = g.arg ? g.arg : ""; tmpdir = true; }
        else if (c == 'q') quiet = true;
        else if (c == 't') tmpdir = true;
        else return 1;
    }
    std::string tmpl = g.ind < argc ? argv[g.ind] : "tmp.XXXXXXXXXX";
    if (g.ind >= argc) tmpdir = true;
    if (tmpdir) {
        if (base.empty()) base = os::self()->getenv("TMPDIR");
        if (base.empty()) base = "/tmp";
        tmpl = join_path(base, tmpl);
    }
    size_t x = tmpl.rfind("XXX");
    if (x == std::string::npos) { if (!quiet) eprintf("mktemp: too few X's in template '%s'\n", tmpl.c_str()); return 1; }
    size_t start = x;
    while (start > 0 && tmpl[start - 1] == 'X') start--;
    size_t n = x + 3 - start;
    static const char cs[] = "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789";
    for (int tries = 0; tries < 100; tries++) {
        std::string p = tmpl;
        uint8_t r[32];
        port::random_bytes(r, sizeof r);
        for (size_t k = 0; k < n; k++) p[start + k] = cs[r[k % 32] % 62];
        if (vfs::exists(p)) continue;
        if (!dry) {
            int e;
            if (dir) {
                e = vfs::mkdir(p, 0700);
            } else {
                os::FileP f;
                e = vfs::open(p, os::WR | os::CREAT | os::EXCL, &f, 0600);
                if (!e) { f.reset(); vfs::chmod(p, 0600); }
            }
            if (e) { if (!quiet) eprintf("mktemp: failed to create %s via template '%s': %s\n", dir ? "directory" : "file", tmpl.c_str(), os::errstr(e)); return 1; }
            if (dir) vfs::chmod(p, 0700);
        }
        os::printf("%s\n", p.c_str());
        return 0;
    }
    return 1;
}

DCMD(truncate, 6, "shrink or extend the size of a file to the specified size")
{
    bool nocreate = false;
    std::string spec, ref;
    os::Getopt g(argc, argv, "cs:r:o", "no-create=c,size:=s,reference:=r");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'c') nocreate = true;
        else if (c == 's') spec = g.arg;
        else if (c == 'r') ref = g.arg;
        else if (c == 'o') {}
        else return 1;
    }
    if (spec.empty() && ref.empty()) { eprintf("truncate: you must specify either '--size' or '--reference'\n"); return 1; }
    int r = 0;
    for (int i = g.ind; i < argc; i++) {
        vfs::Stat st;
        bool ex = vfs::stat(argv[i], &st) == 0;
        if (!ex) {
            if (nocreate) continue;
            os::FileP f;
            int e = vfs::open(argv[i], os::WR | os::CREAT, &f);
            if (e) { eprintf("truncate: cannot open '%s' for writing: %s\n", argv[i], os::errstr(e)); r = 1; continue; }
            st.size = 0;
        }
        long long sz = 0;
        if (!ref.empty()) {
            vfs::Stat rs;
            if (vfs::stat(ref, &rs)) { eprintf("truncate: cannot stat '%s': No such file or directory\n", ref.c_str()); return 1; }
            sz = (long long)rs.size;
        } else {
            std::string s = spec;
            char mode = 0;
            if (strchr("+-<>/%", s[0])) { mode = s[0]; s = s.substr(1); }
            long long v;
            if (!parse_size(s, &v)) { eprintf("truncate: Invalid number: '%s'\n", spec.c_str()); return 1; }
            long long cur = (long long)st.size;
            sz = mode == '+' ? cur + v : mode == '-' ? cur - v : mode == '<' ? std::min(cur, v) : mode == '>' ? std::max(cur, v) : mode == '/' ? cur / v * v : mode == '%' ? (cur + v - 1) / v * v : v;
            if (sz < 0) sz = 0;
        }
        int e = vfs::truncate(argv[i], (uint64_t)sz);
        if (e) { eprintf("truncate: failed to truncate '%s' at %lld bytes: %s\n", argv[i], sz, os::errstr(e)); r = 1; }
    }
    return r;
}

DCMD(dd, 12, "convert and copy a file")
{
    std::string in = "-", outp = "-";
    long long bs = 512, ibs = 512, obs = 512, count = -1, skip = 0, seek = 0;
    bool notrunc = false, ucase = false, lcase = false, sync_ = false, quiet = false, progress = false;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        size_t eq = a.find('=');
        if (eq == std::string::npos) { eprintf("dd: unrecognized operand '%s'\n", a.c_str()); return 1; }
        std::string k = a.substr(0, eq), v = a.substr(eq + 1);
        long long n = 0;
        if (k == "if") in = v;
        else if (k == "of") outp = v;
        else if (k == "bs" && parse_size(v, &n)) ibs = obs = bs = n;
        else if (k == "ibs" && parse_size(v, &n)) ibs = n;
        else if (k == "obs" && parse_size(v, &n)) obs = n;
        else if (k == "count" && parse_size(v, &n)) count = n;
        else if (k == "skip" && parse_size(v, &n)) skip = n;
        else if (k == "seek" && parse_size(v, &n)) seek = n;
        else if (k == "conv") {
            for (auto &x : util::split(v, ',')) {
                if (x == "notrunc") notrunc = true;
                else if (x == "ucase") ucase = true;
                else if (x == "lcase") lcase = true;
                else if (x == "sync") sync_ = true;
                else if (x == "noerror" || x == "fsync" || x == "fdatasync") {}
                else { eprintf("dd: invalid conversion: '%s'\n", x.c_str()); return 1; }
            }
        } else if (k == "status") { quiet = v == "none" || v == "noxfer"; progress = v == "progress"; }
        else if (k == "iflag" || k == "oflag") {}
        else { eprintf("dd: invalid number: '%s'\n", v.c_str()); return 1; }
    }
    (void)obs;
    if (ibs > 65536) { eprintf("dd: memory exhausted by input buffer of size %lld bytes (64 KiB max here)\n", ibs); return 1; }
    os::FileP fi, fo;
    if (in == "-") fi = os::get(0);
    else {
        int e = vfs::open(in, os::RD, &fi);
        if (e) { eprintf("dd: failed to open '%s': %s\n", in.c_str(), os::errstr(e)); return 1; }
    }
    if (outp == "-") fo = os::get(1);
    else {
        int e = vfs::open(outp, os::WR | os::CREAT | (notrunc || seek ? 0 : os::TRUNC), &fo);
        if (e) { eprintf("dd: failed to open '%s': %s\n", outp.c_str(), os::errstr(e)); return 1; }
        if (seek) fo->seek(seek * bs, 0);
    }
    std::vector<char> buf((size_t)ibs);
    if (skip) {
        if (fi->seek(skip * ibs, 0) < 0) {
            for (long long k = 0; k < skip; k++) if (fi->read(buf.data(), ibs) <= 0) break;
        }
    }
    long long fin = 0, pin = 0, fout = 0, pout = 0;
    uint64_t bytes = 0, t0 = os::micros(), lastp = t0;
    while (count < 0 || fin + pin < count) {
        long got = 0;
        // fill one block (pipes may return less)
        while (got < ibs) {
            long k = fi->read(buf.data() + got, ibs - got);
            if (k <= 0) break;
            got += k;
            if (!fi->isatty() && fi->seek(0, 1) >= 0) break;
        }
        if (got <= 0) break;
        if (got == ibs) fin++; else pin++;
        if (sync_ && got < ibs) { memset(buf.data() + got, 0, ibs - got); got = (long)ibs; }
        if (ucase) for (long k = 0; k < got; k++) buf[k] = (char)toupper((unsigned char)buf[k]);
        if (lcase) for (long k = 0; k < got; k++) buf[k] = (char)tolower((unsigned char)buf[k]);
        long w = fo->write(buf.data(), got);
        if (w < 0) { eprintf("dd: error writing '%s': %s\n", outp.c_str(), os::errstr((int)w)); break; }
        if (w == ibs) fout++; else pout++;
        bytes += w;
        if (progress && os::micros() - lastp > 1000000) {
            lastp = os::micros();
            double s = (lastp - t0) / 1e6;
            eprintf("\r%llu bytes (%s) copied, %.0f s, %s/s", (unsigned long long)bytes, os::human(bytes).c_str(), s, os::human((uint64_t)(bytes / s)).c_str());
        }
        if (stop()) break;
    }
    if (!quiet) {
        double s = (os::micros() - t0) / 1e6;
        if (s <= 0) s = 1e-6;
        if (progress) eprintf("\n");
        eprintf("%lld+%lld records in\n%lld+%lld records out\n%llu bytes (%s) copied, %.4f s, %s/s\n", fin, pin, fout, pout, (unsigned long long)bytes,
                os::human(bytes).c_str(), s, os::human((uint64_t)(bytes / s)).c_str());
    }
    return 0;
}

// ---------------------------------------------------------------- mounts
DCMD(mount, 8, "mount a filesystem")
{
    int i = 1;
    std::string type;
    for (; i < argc && argv[i][0] == '-'; i++) {
        if (!strcmp(argv[i], "-t") && i + 1 < argc) type = argv[++i];
        else if (!strcmp(argv[i], "-o") && i + 1 < argc) i++;
    }
    if (i >= argc) {
        for (auto &m : vfs::mounts()) os::printf("%s on %s type %s (%s)\n", m.dev.c_str(), m.dir.c_str(), m.type.c_str(), m.opts.c_str());
        return 0;
    }
    if (os::self()->euid != 0) { eprintf("mount: only root can do that\n"); return 1; }
    std::string a = argv[i], b = i + 1 < argc ? argv[i + 1] : "";
    std::string dir = b.empty() ? a : b;
    if (vfs::abspath(dir) != "/mnt/sd" && a != "/dev/mmcblk0p1" && a != "/dev/mmcblk0") {
        eprintf("mount: %s: the SD card (/dev/mmcblk0p1) can only be mounted on /mnt/sd\n", dir.c_str());
        return 32;
    }
    int e = vfs::mount_sd();
    if (e == -EBUSY) { eprintf("mount: /mnt/sd: /dev/mmcblk0p1 already mounted on /mnt/sd.\n"); return 32; }
    if (e) { eprintf("mount: /mnt/sd: can't read superblock on /dev/mmcblk0p1 (no SD card?)\n"); return 32; }
    return 0;
}

DCMD(umount, 8, "unmount filesystems")
{
    if (argc < 2) { eprintf("umount: bad usage\nTry 'umount --help' for more information.\n"); return 1; }
    if (os::self()->euid != 0) { eprintf("umount: only root can do that\n"); return 1; }
    std::string a = argv[argc - 1];
    if (vfs::abspath(a) != "/mnt/sd" && a != "/dev/mmcblk0p1") { eprintf("umount: %s: not mounted.\n", a.c_str()); return 32; }
    int e = vfs::umount_sd();
    if (e == -EBUSY) { eprintf("umount: /mnt/sd: target is busy.\n"); return 32; }
    if (e) { eprintf("umount: /mnt/sd: not mounted.\n"); return 32; }
    return 0;
}

DCMD(lsblk, 8, "list block devices")
{
    os::printf("NAME        MAJ:MIN RM   SIZE RO TYPE MOUNTPOINTS\n");
    int k = 0;
    for (auto &p : port::partitions()) {
        std::string mp = p.subtype == 0x83 || p.name == "rootfs" || p.name == "vfs" ? "/" : "";
        os::printf("mtdblock%-3d  31:%-3d  0 %5s  0 part %s\n", k, k, os::human(p.size).c_str(), mp.c_str());
        (void)p.name;
        k++;
    }
    if (port::sd_dir()) {
        port::FsInfo fi;
        port::fs_info(port::sd_dir(), &fi);
        os::printf("mmcblk0     179:0    1 %5s  0 disk \n└─mmcblk0p1 179:1    1 %5s  0 part /mnt/sd\n", os::human(fi.total).c_str(), os::human(fi.total).c_str());
    }
    return 0;
}
