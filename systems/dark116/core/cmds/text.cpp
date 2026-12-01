// Text tools: head tail wc sort uniq cut paste tr nl rev fold column comm join diff cmp strings od xxd
// hexdump base64 base32 expand unexpand grep egrep fgrep shuf split tac fmt.
#include "common.h"
#include "../port.h"
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <algorithm>
#include <map>
#include <set>

using namespace cmd;

static std::string join_path(const std::string &d, const std::string &n) { return d.empty() ? n : (d.back() == '/' ? d + n : d + "/" + n); }

// "-5" means "-n 5" for head and tail
static void legacy_count(int &argc, char **&argv, std::vector<char *> &store, char flag)
{
    store.assign(argv, argv + argc);
    for (size_t i = 1; i < store.size(); i++) {
        const char *a = store[i];
        if (a[0] == '-' && isdigit((unsigned char)a[1])) {
            static thread_local std::string buf[4];
            static thread_local int bi = 0;
            std::string &b = buf[bi++ & 3];
            b = std::string("-") + flag;
            store[i] = &b[0];
            static thread_local std::string nb[4];
            static thread_local int ni = 0;
            std::string &n = nb[ni++ & 3];
            n = a + 1;
            store.insert(store.begin() + i + 1, &n[0]);
            break;
        }
        if (!strcmp(a, "--")) break;
    }
    argc = (int)store.size();
    store.push_back(nullptr);
    argv = store.data();
}

DCMD(head, 8, "output the first part of files")
{
    std::vector<char *> st;
    legacy_count(argc, argv, st, 'n');
    long long n = 10;
    bool bytes = false, quiet = false, verbose = false, neg = false;
    os::Getopt g(argc, argv, "n:c:qvz", "lines:=n,bytes:=c,quiet=q,silent=q,verbose=v");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'n' || c == 'c') {
            std::string v = g.arg;
            neg = !v.empty() && v[0] == '-';
            if (neg) v = v.substr(1);
            if (!parse_size(v, &n)) { eprintf("head: invalid number of %s: '%s'\n", c == 'n' ? "lines" : "bytes", g.arg); return 1; }
            bytes = c == 'c';
        } else if (c == 'q') quiet = true;
        else if (c == 'v') verbose = true;
        else if (c == 'z') {}
        else return 1;
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) ops.push_back("-");
    int r = 0;
    bool hdr = (ops.size() > 1 && !quiet) || verbose;
    for (size_t k = 0; k < ops.size(); k++) {
        os::FileP f;
        if (!open_in("head", ops[k], &f)) { r = 1; continue; }
        if (hdr) os::printf("%s==> %s <==\n", k ? "\n" : "", ops[k] == "-" ? "standard input" : ops[k].c_str());
        if (bytes) {
            if (neg) {
                std::string all;
                char b[512];
                long m;
                while ((m = f->read(b, sizeof b)) > 0) all.append(b, m);
                if ((long long)all.size() > n) os::outn(all.data(), all.size() - n);
                continue;
            }
            long long left = n;
            char b[512];
            while (left > 0) {
                long m = f->read(b, (size_t)std::min<long long>(left, sizeof b));
                if (m <= 0) break;
                os::outn(b, m);
                left -= m;
            }
            continue;
        }
        os::Reader rd(f);
        std::string l;
        bool nl;
        if (neg) {
            std::vector<std::pair<std::string, bool>> all;
            while (rd.getline_nl(l, &nl)) all.push_back({l, nl});
            for (long long i = 0; i + n < (long long)all.size(); i++) { out(all[i].first); if (all[i].second) os::outc('\n'); }
            continue;
        }
        for (long long i = 0; i < n && rd.getline_nl(l, &nl); i++) {
            out(l);
            if (nl) os::outc('\n');
        }
    }
    return r;
}

DCMD(tail, 10, "output the last part of files")
{
    std::vector<char *> st;
    legacy_count(argc, argv, st, 'n');
    long long n = 10;
    bool bytes = false, quiet = false, verbose = false, from_start = false, follow = false, retry = false;
    double sleep_s = 1.0;
    os::Getopt g(argc, argv, "n:c:qvfFs:z", "lines:=n,bytes:=c,quiet=q,silent=q,verbose=v,follow=f,retry=#300,sleep-interval:=s");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'n' || c == 'c') {
            std::string v = g.arg;
            from_start = !v.empty() && v[0] == '+';
            if (!v.empty() && (v[0] == '+' || v[0] == '-')) v = v.substr(1);
            if (!parse_size(v, &n)) { eprintf("tail: invalid number of %s: '%s'\n", c == 'n' ? "lines" : "bytes", g.arg); return 1; }
            bytes = c == 'c';
        } else if (c == 'q') quiet = true;
        else if (c == 'v') verbose = true;
        else if (c == 'f') follow = true;
        else if (c == 'F') follow = retry = true;
        else if (c == 's') sleep_s = atof(g.arg);
        else if (c == 300) retry = true;
        else if (c == 'z') {}
        else return 1;
    }
    (void)retry;
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) ops.push_back("-");
    int r = 0;
    bool hdr = (ops.size() > 1 && !quiet) || verbose;
    struct Fol { std::string name; os::FileP f; uint64_t pos; };
    std::vector<Fol> fol;
    for (size_t k = 0; k < ops.size(); k++) {
        os::FileP f;
        if (!open_in("tail", ops[k], &f)) { r = 1; continue; }
        if (hdr) os::printf("%s==> %s <==\n", k ? "\n" : "", ops[k] == "-" ? "standard input" : ops[k].c_str());
        // read everything (seekable files only need the end)
        std::string data;
        long size = f->seek(0, 2);
        if (size >= 0 && !bytes && !from_start) {
            // read backwards in chunks until n newlines are found
            long pos = size;
            long need = (long)n;
            std::string tailbuf;
            char b[512];
            while (pos > 0) {
                long chunk = pos > 512 ? 512 : pos;
                pos -= chunk;
                f->seek(pos, 0);
                long m = f->read(b, chunk);
                if (m <= 0) break;
                tailbuf.insert(0, b, m);
                long cnt = 0;
                for (size_t q = 0; q + 1 < tailbuf.size(); q++) if (tailbuf[q] == '\n') cnt++;
                if (cnt >= need) break;
            }
            data = tailbuf;
            f->seek(size, 0);
        } else {
            if (size >= 0) f->seek(0, 0);
            char b[512];
            long m;
            while ((m = f->read(b, sizeof b)) > 0) {
                data.append(b, m);
                if (data.size() > 8 * 1024 * 1024) break;
            }
        }
        if (bytes) {
            if (from_start) out(data.size() >= (size_t)(n ? n - 1 : 0) ? data.substr(n ? n - 1 : 0) : "");
            else out(data.size() > (size_t)n ? data.substr(data.size() - n) : data);
        } else {
            std::vector<size_t> starts = {0};
            for (size_t q = 0; q < data.size(); q++)
                if (data[q] == '\n' && q + 1 < data.size()) starts.push_back(q + 1);
            size_t first;
            if (from_start) first = n > 0 ? std::min((size_t)(n - 1), starts.size()) : 0;
            else first = starts.size() > (size_t)n ? starts.size() - n : 0;
            if (first < starts.size()) out(data.substr(starts[first]));
            if (n == 0 && !from_start) {}
        }
        if (follow && ops[k] != "-") fol.push_back({ops[k], f, (uint64_t)(size >= 0 ? size : data.size())});
    }
    if (!follow || fol.empty()) return r;
    os::flush();
    std::string last = fol.size() > 1 ? fol.back().name : "";
    while (!stop()) {
        for (auto &x : fol) {
            vfs::Stat s;
            if (vfs::stat(x.name, &s) == 0 && s.size < x.pos) {
                eprintf("tail: %s: file truncated\n", x.name.c_str());
                x.pos = 0;
            }
            if (vfs::stat(x.name, &s) == 0 && s.size > x.pos) {
                os::FileP f;
                if (vfs::open(x.name, os::RD, &f)) continue;
                f->seek((long)x.pos, 0);
                char b[512];
                long m;
                std::string got;
                while ((m = f->read(b, sizeof b)) > 0) got.append(b, m);
                x.pos += got.size();
                if (fol.size() > 1 && last != x.name) { os::printf("\n==> %s <==\n", x.name.c_str()); last = x.name; }
                out(got);
                os::flush();
            }
        }
        os::sleep_ms((uint32_t)(sleep_s * 1000));
    }
    return r;
}

DCMD(wc, 8, "print newline, word, and byte counts for each file")
{
    bool l = false, w = false, cb = false, m = false, L = false;
    os::Getopt g(argc, argv, "lwcmL", "lines=l,words=w,bytes=c,chars=m,max-line-length=L");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'l') l = true;
        else if (c == 'w') w = true;
        else if (c == 'c') cb = true;
        else if (c == 'm') m = true;
        else if (c == 'L') L = true;
        else return 1;
    }
    if (!(l || w || cb || m || L)) l = w = cb = true;
    auto ops = operands(argc, argv, g.ind);
    bool stdin_only = ops.empty();
    if (ops.empty()) ops.push_back("-");
    struct Cnt { unsigned long long l = 0, w = 0, c = 0, m = 0, L = 0; std::string name; };
    std::vector<Cnt> all;
    Cnt tot;
    int r = 0;
    for (auto &p : ops) {
        os::FileP f;
        if (!open_in("wc", p, &f)) { r = 1; continue; }
        Cnt k;
        k.name = p == "-" && stdin_only ? "" : p;
        char b[512];
        long n;
        bool inword = false;
        unsigned long long col = 0;
        while ((n = f->read(b, sizeof b)) > 0) {
            for (long i = 0; i < n; i++) {
                unsigned char ch = (unsigned char)b[i];
                k.c++;
                if ((ch & 0xC0) != 0x80) k.m++;
                if (ch == '\n') { k.l++; if (col > k.L) k.L = col; col = 0; }
                else if (ch == '\t') col = (col / 8 + 1) * 8;
                else if ((ch & 0xC0) != 0x80) col++;
                bool sp = isspace(ch);
                if (!sp && !inword) k.w++;
                inword = !sp;
            }
            if (stop()) return 130;
        }
        if (col > k.L) k.L = col;
        tot.l += k.l, tot.w += k.w, tot.c += k.c, tot.m += k.m, tot.L = std::max(tot.L, k.L);
        all.push_back(k);
    }
    if (all.size() > 1) { tot.name = "total"; all.push_back(tot); }
    int width = 1;
    for (auto &k : all) width = std::max(width, (int)std::to_string(std::max({k.l, k.w, k.c})).size());
    int fields = l + w + cb + m + L;
    if (fields == 1 && all.size() == 1) width = 0;
    for (auto &k : all) {
        std::string o;
        auto add = [&](unsigned long long v) { o += (o.empty() ? "" : " ") + os::format("%*llu", width, v); };
        if (l) add(k.l);
        if (w) add(k.w);
        if (m) add(k.m);
        if (cb) add(k.c);
        if (L) add(k.L);
        if (!k.name.empty()) o += " " + k.name;
        os::printf("%s\n", o.c_str());
    }
    return r;
}

// ---------------------------------------------------------------- sort
namespace {
struct Key { int f1 = 0, c1 = 0, f2 = -1, c2 = 0; bool n = false, r = false, f = false, b = false, h = false, g = false, M = false, V = false; };
struct Sorter {
    std::vector<Key> keys;
    bool num = false, rev = false, fold = false, blanks = false, human = false, gen = false, month = false, version = false;
    char sep = 0;
    bool stable = false, dict = false;

    std::string field_range(const std::string &line, const Key &k) const
    {
        // split into fields
        std::vector<std::pair<size_t, size_t>> fs;
        if (sep) {
            size_t s = 0;
            for (;;) {
                size_t e = line.find(sep, s);
                fs.push_back({s, e == std::string::npos ? line.size() : e});
                if (e == std::string::npos) break;
                s = e + 1;
            }
        } else {
            size_t i = 0;
            while (i < line.size()) {
                size_t s = i;
                while (i < line.size() && isblank((unsigned char)line[i])) i++;
                while (i < line.size() && !isblank((unsigned char)line[i])) i++;
                fs.push_back({s, i});
            }
            if (fs.empty()) fs.push_back({0, 0});
        }
        if (k.f1 - 1 >= (int)fs.size()) return "";
        size_t start = fs[k.f1 - 1].first;
        if (k.b || blanks) while (start < line.size() && isblank((unsigned char)line[start])) start++;
        if (k.c1 > 1) start = std::min(line.size(), start + k.c1 - 1);
        size_t end = line.size();
        if (k.f2 >= 1) {
            if (k.f2 - 1 < (int)fs.size()) {
                end = k.c2 > 0 ? std::min(fs[k.f2 - 1].first + k.c2, fs[k.f2 - 1].second) : fs[k.f2 - 1].second;
            }
        }
        if (end < start) return "";
        return line.substr(start, end - start);
    }

    static double human_val(const std::string &s)
    {
        char *e;
        double v = strtod(s.c_str(), &e);
        const char *u = "KMGTPE";
        const char *p = *e ? strchr(u, toupper((unsigned char)*e)) : nullptr;
        if (p) v *= pow(1024, p - u + 1);
        return v;
    }
    static int month_of(const std::string &s)
    {
        static const char *m[] = {"JAN", "FEB", "MAR", "APR", "MAY", "JUN", "JUL", "AUG", "SEP", "OCT", "NOV", "DEC"};
        std::string t = util::upper(util::trim(s)).substr(0, 3);
        for (int i = 0; i < 12; i++) if (t == m[i]) return i + 1;
        return 0;
    }
    static int vercmp(const std::string &a, const std::string &b)
    {
        size_t i = 0, j = 0;
        while (i < a.size() && j < b.size()) {
            if (isdigit((unsigned char)a[i]) && isdigit((unsigned char)b[j])) {
                size_t i2 = i, j2 = j;
                while (i2 < a.size() && isdigit((unsigned char)a[i2])) i2++;
                while (j2 < b.size() && isdigit((unsigned char)b[j2])) j2++;
                unsigned long long x = strtoull(a.substr(i, i2 - i).c_str(), nullptr, 10), y = strtoull(b.substr(j, j2 - j).c_str(), nullptr, 10);
                if (x != y) return x < y ? -1 : 1;
                i = i2, j = j2;
            } else {
                if (a[i] != b[j]) return (unsigned char)a[i] < (unsigned char)b[j] ? -1 : 1;
                i++, j++;
            }
        }
        return (a.size() - i) < (b.size() - j) ? -1 : (a.size() - i) > (b.size() - j);
    }

    int cmp_key(const std::string &a, const std::string &b, const Key &k) const
    {
        bool n = k.n || num, f = k.f || fold, h = k.h || human, g = k.g || gen, M = k.M || month, V = k.V || version;
        if (n || h || g) {
            double x = h ? human_val(util::trim(a)) : g ? strtod(a.c_str(), nullptr) : strtod(a.c_str(), nullptr);
            double y = h ? human_val(util::trim(b)) : g ? strtod(b.c_str(), nullptr) : strtod(b.c_str(), nullptr);
            if (x != y) return x < y ? -1 : 1;
            return 0;
        }
        if (M) { int x = month_of(a), y = month_of(b); return x < y ? -1 : x > y; }
        if (V) return vercmp(a, b);
        std::string x = a, y = b;
        if (dict) {
            auto d = [](std::string s) { std::string o; for (char c : s) if (isalnum((unsigned char)c) || isblank((unsigned char)c)) o += c; return o; };
            x = d(x), y = d(y);
        }
        if (f) { x = util::upper(x); y = util::upper(y); }
        return x < y ? -1 : x > y ? 1 : 0;
    }

    int compare(const std::string &a, const std::string &b) const
    {
        if (keys.empty()) {
            Key k;
            k.f1 = 1;
            std::string x = a, y = b;
            if (blanks) {
                x = x.substr(std::min(x.size(), x.find_first_not_of(" \t") == std::string::npos ? x.size() : x.find_first_not_of(" \t")));
                y = y.substr(std::min(y.size(), y.find_first_not_of(" \t") == std::string::npos ? y.size() : y.find_first_not_of(" \t")));
            }
            int c = cmp_key(x, y, k);
            if (c == 0 && !stable && (num || human || gen || month || fold || version)) c = a < b ? -1 : a > b;
            return rev ? -c : c;
        }
        for (auto &k : keys) {
            int c = cmp_key(field_range(a, k), field_range(b, k), k);
            if (c) return (k.r || rev) ? -c : c;
        }
        if (stable) return 0;
        int c = a < b ? -1 : a > b;
        return rev ? -c : c;
    }
};
}  // namespace

static bool parse_key(const std::string &s, Key *k)
{
    size_t comma = s.find(',');
    std::string a = s.substr(0, comma), b = comma == std::string::npos ? "" : s.substr(comma + 1);
    auto part = [&](std::string p, int *f, int *c, bool end) {
        size_t i = 0;
        while (i < p.size() && isdigit((unsigned char)p[i])) i++;
        *f = atoi(p.substr(0, i).c_str());
        if (i < p.size() && p[i] == '.') {
            size_t j = ++i;
            while (i < p.size() && isdigit((unsigned char)p[i])) i++;
            *c = atoi(p.substr(j, i - j).c_str());
        }
        for (; i < p.size(); i++) {
            switch (p[i]) {
                case 'n': k->n = true; break;
                case 'r': k->r = true; break;
                case 'f': k->f = true; break;
                case 'b': k->b = true; break;
                case 'h': k->h = true; break;
                case 'g': k->g = true; break;
                case 'M': k->M = true; break;
                case 'V': k->V = true; break;
                case 'd': case 'i': break;
                default: return false;
            }
        }
        (void)end;
        return true;
    };
    if (!part(a, &k->f1, &k->c1, false) || k->f1 < 1) return false;
    if (!b.empty() && !part(b, &k->f2, &k->c2, true)) return false;
    return true;
}

DCMD(sort, 12, "sort lines of text files")
{
    Sorter s;
    bool uniq = false, check = false, zero = false;
    std::string outfile;
    os::Getopt g(argc, argv, "nrfbuk:t:o:cCshgMVdzTS:", "numeric-sort=n,reverse=r,ignore-case=f,ignore-leading-blanks=b,unique=u,key:=k,"
                                                    "field-separator:=t,output:=o,check=c,stable=s,human-numeric-sort=h,general-numeric-sort=g,month-sort=M,version-sort=V,dictionary-order=d,zero-terminated=z,buffer-size:=S,parallel:=#300");
    int c;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 'n': s.num = true; break;
            case 'r': s.rev = true; break;
            case 'f': s.fold = true; break;
            case 'b': s.blanks = true; break;
            case 'u': uniq = true; break;
            case 'k': { Key k; if (!parse_key(g.arg, &k)) { eprintf("sort: invalid number at field start: invalid count at start of '%s'\n", g.arg); return 2; } s.keys.push_back(k); break; }
            case 't':
                if (strlen(g.arg) != 1 && strcmp(g.arg, "\\t")) { eprintf("sort: multi-character tab '%s'\n", g.arg); return 2; }
                s.sep = !strcmp(g.arg, "\\t") ? '\t' : g.arg[0];
                break;
            case 'o': outfile = g.arg; break;
            case 'c': case 'C': check = true; break;
            case 's': s.stable = true; break;
            case 'h': s.human = true; break;
            case 'g': s.gen = true; break;
            case 'M': s.month = true; break;
            case 'V': s.version = true; break;
            case 'd': s.dict = true; break;
            case 'z': zero = true; break;
            case 'T': case 'S': case 300: break;
            default: eprintf("Try 'sort --help' for more information.\n"); return 2;
        }
    }
    auto ops = operands(argc, argv, g.ind);
    std::vector<std::string> lines;
    int r = 0;
    if (zero) {
        for (auto &p : (ops.empty() ? std::vector<std::string>{"-"} : ops)) {
            std::string d;
            if (!slurp("sort", p, &d)) { r = 2; continue; }
            for (auto &x : util::split(d, '\0')) lines.push_back(x);
            if (!lines.empty() && lines.back().empty()) lines.pop_back();
        }
    } else
        r = each_line("sort", ops, [&](const std::string &l, bool, const std::string &) {
            lines.push_back(l);
            return lines.size() < 200000;
        }) ? 2 : 0;
    if (check) {
        for (size_t i = 1; i < lines.size(); i++) {
            int cmpv = s.compare(lines[i - 1], lines[i]);
            if (cmpv > 0 || (uniq && cmpv == 0)) {
                eprintf("sort: %s:%d: disorder: %s\n", ops.empty() ? "-" : ops[0].c_str(), (int)i + 1, lines[i].c_str());
                return 1;
            }
        }
        return 0;
    }
    std::stable_sort(lines.begin(), lines.end(), [&](const std::string &a, const std::string &b) { return s.compare(a, b) < 0; });
    if (uniq) {
        std::vector<std::string> u;
        for (auto &l : lines)
            if (u.empty() || s.compare(u.back(), l) != 0) u.push_back(l);
        lines.swap(u);
    }
    std::string o;
    for (auto &l : lines) { o += l; o += zero ? '\0' : '\n'; }
    if (!outfile.empty()) {
        int e = vfs::write_file(outfile, o);
        if (e) { eprintf("sort: open failed: %s: %s\n", outfile.c_str(), os::errstr(e)); return 2; }
        return r;
    }
    out(o);
    return r;
}

DCMD(uniq, 8, "report or omit repeated lines")
{
    bool count = false, dups = false, uniqonly = false, icase = false, all_dups = false;
    long long skipf = 0, skipc = 0, width = -1;
    os::Getopt g(argc, argv, "cduiDf:s:w:z", "count=c,repeated=d,unique=u,ignore-case=i,all-repeated=D,skip-fields:=f,skip-chars:=s,check-chars:=w");
    int c;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 'c': count = true; break;
            case 'd': dups = true; break;
            case 'u': uniqonly = true; break;
            case 'i': icase = true; break;
            case 'D': all_dups = true; break;
            case 'f': util::to_long(g.arg, &skipf); break;
            case 's': util::to_long(g.arg, &skipc); break;
            case 'w': util::to_long(g.arg, &width); break;
            case 'z': break;
            default: return 1;
        }
    }
    auto ops = operands(argc, argv, g.ind);
    std::string infile = ops.size() > 0 ? ops[0] : "-";
    std::string outfile = ops.size() > 1 ? ops[1] : "";
    auto keyof = [&](const std::string &l) {
        size_t i = 0;
        for (long long f = 0; f < skipf; f++) {
            while (i < l.size() && isblank((unsigned char)l[i])) i++;
            while (i < l.size() && !isblank((unsigned char)l[i])) i++;
        }
        i = std::min(l.size(), i + (size_t)skipc);
        std::string k = l.substr(i);
        if (width >= 0) k = k.substr(0, width);
        return icase ? util::lower(k) : k;
    };
    std::string o;
    std::string prev, prevkey;
    long long n = 0;
    bool have = false;
    std::vector<std::string> group;
    auto flush = [&]() {
        if (!have) return;
        bool isdup = n > 1;
        if (all_dups) { if (isdup) for (auto &x : group) o += x + "\n"; }
        else if ((dups && !isdup) || (uniqonly && isdup)) {}
        else o += (count ? os::format("%7lld ", n) : "") + prev + "\n";
        group.clear();
    };
    int r = each_line("uniq", {infile}, [&](const std::string &l, bool, const std::string &) {
        std::string k = keyof(l);
        if (have && k == prevkey) {
            n++;
            if (all_dups) group.push_back(l);
        } else {
            flush();
            prev = l;
            prevkey = k;
            n = 1;
            have = true;
            if (all_dups) group.push_back(l);
        }
        if (o.size() > 2048 && outfile.empty()) { out(o); o.clear(); }
        return true;
    });
    flush();
    if (!outfile.empty()) vfs::write_file(outfile, o);
    else out(o);
    return r;
}

// ---------------------------------------------------------------- cut / paste / tr
static bool parse_list(const std::string &s, std::vector<std::pair<long, long>> *out)
{
    for (auto &part : util::split(s, ',')) {
        if (part.empty()) return false;
        size_t d = part.find('-');
        long a, b;
        if (d == std::string::npos) { a = b = atol(part.c_str()); if (a < 1) return false; }
        else {
            a = d == 0 ? 1 : atol(part.substr(0, d).c_str());
            b = d + 1 >= part.size() ? 1L << 30 : atol(part.substr(d + 1).c_str());
            if (a < 1 || b < a) return false;
        }
        out->push_back({a, b});
    }
    return true;
}
static bool in_list(const std::vector<std::pair<long, long>> &l, long k)
{
    for (auto &p : l) if (k >= p.first && k <= p.second) return true;
    return false;
}

DCMD(cut, 8, "remove sections from each line of files")
{
    std::string fl, bl, cl;
    char delim = '\t';
    std::string outdelim;
    bool only_delim = false, complement = false, have_od = false;
    os::Getopt g(argc, argv, "f:b:c:d:snz", "fields:=f,bytes:=b,characters:=c,delimiter:=d,only-delimited=s,complement=#300,output-delimiter:=#301");
    int c;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 'f': fl = g.arg; break;
            case 'b': bl = g.arg; break;
            case 'c': cl = g.arg; break;
            case 'd':
                if (strlen(g.arg) != 1) { eprintf("cut: the delimiter must be a single character\n"); return 1; }
                delim = g.arg[0];
                break;
            case 's': only_delim = true; break;
            case 300: complement = true; break;
            case 301: outdelim = g.arg; have_od = true; break;
            case 'n': case 'z': break;
            default: return 1;
        }
    }
    int modes = !fl.empty() + !bl.empty() + !cl.empty();
    if (modes != 1) { eprintf("cut: you must specify a list of bytes, characters, or fields\nTry 'cut --help' for more information.\n"); return 1; }
    std::vector<std::pair<long, long>> list;
    if (!parse_list(fl + bl + cl, &list)) { eprintf("cut: invalid byte, character or field list\n"); return 1; }
    if (!have_od) outdelim = std::string(1, delim);
    std::string o;
    int r = each_line("cut", operands(argc, argv, g.ind), [&](const std::string &l, bool, const std::string &) {
        std::string res;
        if (!fl.empty()) {
            if (l.find(delim) == std::string::npos) {
                if (!only_delim) o += l + "\n";
                return true;
            }
            auto fs = util::split(l, delim);
            bool first = true;
            for (size_t k = 0; k < fs.size(); k++) {
                if (in_list(list, (long)k + 1) == complement) continue;
                if (!first) res += outdelim;
                res += fs[k];
                first = false;
            }
        } else if (!bl.empty()) {
            for (size_t k = 0; k < l.size(); k++)
                if (in_list(list, (long)k + 1) != complement) res += l[k];
        } else {
            long idx = 0;
            for (size_t k = 0; k < l.size();) {
                size_t len = 1;
                unsigned char ch = (unsigned char)l[k];
                if (ch >= 0xF0) len = 4; else if (ch >= 0xE0) len = 3; else if (ch >= 0xC0) len = 2;
                idx++;
                if (in_list(list, idx) != complement) res += l.substr(k, len);
                k += len;
            }
        }
        o += res + "\n";
        if (o.size() > 2048) { out(o); o.clear(); }
        return true;
    });
    out(o);
    return r;
}

DCMD(paste, 8, "merge lines of files")
{
    std::string delims = "\t";
    bool serial = false;
    os::Getopt g(argc, argv, "d:sz", "delimiters:=d,serial=s");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'd') delims = util::unescape(g.arg);
        else if (c == 's') serial = true;
        else if (c == 'z') {}
        else return 1;
    }
    if (delims.empty()) delims = std::string(1, '\0');
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) ops.push_back("-");
    std::vector<std::shared_ptr<os::Reader>> rs;
    for (auto &p : ops) {
        os::FileP f;
        if (!open_in("paste", p, &f)) return 1;
        rs.push_back(std::make_shared<os::Reader>(f));
    }
    std::string o;
    if (serial) {
        for (auto &rd : rs) {
            std::string l, line;
            size_t k = 0;
            bool first = true;
            while (rd->getline(l)) {
                if (!first) { char d = delims[k++ % delims.size()]; if (d) line += d; }
                line += l;
                first = false;
            }
            o += line + "\n";
        }
        out(o);
        return 0;
    }
    for (;;) {
        bool any = false;
        std::string line;
        for (size_t k = 0; k < rs.size(); k++) {
            std::string l;
            if (rs[k]->getline(l)) any = true;
            else l.clear();
            line += l;
            if (k + 1 < rs.size()) { char d = delims[k % delims.size()]; if (d) line += d; }
        }
        if (!any) break;
        o += line + "\n";
        if (o.size() > 2048) { out(o); o.clear(); }
    }
    out(o);
    return 0;
}

static std::string tr_set(const std::string &spec, bool *ok)
{
    std::string s = util::unescape(spec), o;
    *ok = true;
    for (size_t i = 0; i < s.size(); i++) {
        if (s[i] == '[' && i + 1 < s.size() && s[i + 1] == ':') {
            size_t e = s.find(":]", i + 2);
            if (e != std::string::npos) {
                std::string cls = s.substr(i + 2, e - i - 2);
                for (int c = 0; c < 256; c++) {
                    bool in = cls == "alpha" ? isalpha(c) : cls == "digit" ? isdigit(c) : cls == "alnum" ? isalnum(c) : cls == "upper" ? isupper(c) : cls == "lower" ? islower(c)
                            : cls == "space" ? isspace(c) : cls == "blank" ? (c == ' ' || c == '\t') : cls == "punct" ? ispunct(c) : cls == "print" ? isprint(c)
                            : cls == "graph" ? isgraph(c) : cls == "cntrl" ? iscntrl(c) : cls == "xdigit" ? isxdigit(c) : false;
                    if (c >= 128) in = false;
                    if (in) o += (char)c;
                }
                i = e + 1;
                continue;
            }
        }
        if (s[i] == '[' && i + 3 < s.size() && s[i + 2] == '*') {
            // [c*n]
            size_t e = s.find(']', i);
            if (e != std::string::npos) {
                int n = atoi(s.substr(i + 3, e - i - 3).c_str());
                o += std::string(n > 0 ? n : 1, s[i + 1]);
                i = e;
                continue;
            }
        }
        if (i + 2 < s.size() && s[i + 1] == '-') {
            unsigned char a = (unsigned char)s[i], b = (unsigned char)s[i + 2];
            if (b < a) { *ok = false; return ""; }
            for (int c = a; c <= b; c++) o += (char)c;
            i += 2;
            continue;
        }
        o += s[i];
    }
    return o;
}

DCMD(tr, 8, "translate or delete characters")
{
    bool del = false, squeeze = false, comp = false, trunc = false;
    int i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        std::string a = argv[i];
        if (a == "--") { i++; break; }
        if (a == "--delete") { del = true; continue; }
        if (a == "--squeeze-repeats") { squeeze = true; continue; }
        if (a == "--complement") { comp = true; continue; }
        if (a == "--truncate-set1") { trunc = true; continue; }
        for (size_t k = 1; k < a.size(); k++) {
            if (a[k] == 'd') del = true;
            else if (a[k] == 's') squeeze = true;
            else if (a[k] == 'c' || a[k] == 'C') comp = true;
            else if (a[k] == 't') trunc = true;
            else { eprintf("tr: invalid option -- '%c'\n", a[k]); return 1; }
        }
    }
    auto ops = operands(argc, argv, i);
    if (ops.empty()) { eprintf("tr: missing operand\nTry 'tr --help' for more information.\n"); return 1; }
    bool ok1, ok2 = true;
    std::string s1 = tr_set(ops[0], &ok1), s2 = ops.size() > 1 ? tr_set(ops[1], &ok2) : "";
    if (!ok1 || !ok2) { eprintf("tr: range-endpoints are in reverse collating sequence order\n"); return 1; }
    if (!del && !squeeze && ops.size() < 2) { eprintf("tr: missing operand after '%s'\nTwo strings must be given when translating.\n", ops[0].c_str()); return 1; }
    bool in1[256] = {false};
    for (unsigned char c : s1) in1[c] = true;
    if (comp) for (auto &b : in1) b = !b;
    unsigned char map[256];
    for (int c = 0; c < 256; c++) map[c] = (unsigned char)c;
    bool in2[256] = {false};
    if (!del && !s2.empty()) {
        if (comp) {
            for (int c = 0; c < 256; c++) if (in1[c]) map[c] = (unsigned char)s2.back();
        } else {
            if (trunc && s1.size() > s2.size()) s1.resize(s2.size());
            for (size_t k = 0; k < s1.size(); k++) map[(unsigned char)s1[k]] = (unsigned char)(k < s2.size() ? s2[k] : s2.back());
        }
    }
    const std::string &sq = (del || s2.empty()) ? s1 : s2;
    for (unsigned char c : sq) in2[c] = true;
    if (squeeze && (del || s2.empty()) && comp) for (auto &b : in2) b = !b;
    char b[512];
    long n;
    int last = -1;
    while ((n = os::read(0, b, sizeof b)) > 0) {
        std::string o;
        for (long k = 0; k < n; k++) {
            unsigned char c = (unsigned char)b[k];
            if (del && in1[c]) continue;
            if (!del && !s2.empty()) c = map[c];
            if (squeeze && in2[c] && last == c) continue;
            last = c;
            o += (char)c;
        }
        out(o);
    }
    return 0;
}

// ---------------------------------------------------------------- small filters
DCMD(nl, 8, "number lines of files")
{
    std::string style = "t", sep = "\t";
    long long start = 1, inc = 1, width = 6;
    std::string fmt = "rn";
    os::Getopt g(argc, argv, "b:s:v:i:w:n:", "body-numbering:=b,number-separator:=s,starting-line-number:=v,line-increment:=i,number-width:=w,number-format:=n");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'b') style = g.arg;
        else if (c == 's') sep = g.arg;
        else if (c == 'v') util::to_long(g.arg, &start);
        else if (c == 'i') util::to_long(g.arg, &inc);
        else if (c == 'w') util::to_long(g.arg, &width);
        else if (c == 'n') fmt = g.arg;
        else return 1;
    }
    long long n = start;
    std::string o;
    int r = each_line("nl", operands(argc, argv, g.ind), [&](const std::string &l, bool, const std::string &) {
        bool num = style == "a" || (style == "t" && !l.empty());
        if (num) {
            if (fmt == "ln") o += os::format("%-*lld", (int)width, n);
            else if (fmt == "rz") o += os::format("%0*lld", (int)width, n);
            else o += os::format("%*lld", (int)width, n);
            o += sep + l + "\n";
            n += inc;
        } else o += std::string(width, ' ') + std::string(sep.size(), ' ') + l + "\n";
        if (o.size() > 2048) { out(o); o.clear(); }
        return true;
    });
    out(o);
    return r;
}

DCMD(rev, 6, "reverse lines characterwise")
{
    std::string o;
    int r = each_line("rev", operands(argc, argv, 1), [&](const std::string &l, bool nl, const std::string &) {
        // reverse by UTF-8 characters
        std::vector<std::string> ch;
        for (size_t k = 0; k < l.size();) {
            size_t len = 1;
            unsigned char c = (unsigned char)l[k];
            if (c >= 0xF0) len = 4; else if (c >= 0xE0) len = 3; else if (c >= 0xC0) len = 2;
            ch.push_back(l.substr(k, len));
            k += len;
        }
        for (auto it = ch.rbegin(); it != ch.rend(); ++it) o += *it;
        if (nl) o += "\n";
        return true;
    });
    out(o);
    return r;
}

DCMD(tac, 8, "concatenate and print files in reverse")
{
    auto ops = operands(argc, argv, 1);
    if (ops.empty()) ops.push_back("-");
    int r = 0;
    for (auto &p : ops) {
        std::string d;
        if (!slurp("tac", p, &d)) { r = 1; continue; }
        std::vector<std::string> ls = util::split(d, '\n');
        bool trailing = !d.empty() && d.back() == '\n';
        if (trailing) ls.pop_back();
        std::string o;
        for (size_t k = ls.size(); k-- > 0;) o += ls[k] + "\n";
        if (!trailing && !o.empty()) {
            // like GNU tac: the unterminated last line is printed without a newline before the rest
            o.pop_back();
            size_t nl = o.find('\n');
            if (nl != std::string::npos) o = o.substr(0, nl) + o.substr(nl + 1) + "\n";
        }
        out(o);
    }
    return r;
}

DCMD(fold, 8, "wrap each input line to fit in specified width")
{
    long long width = 80;
    bool spaces = false, bytes = false;
    std::vector<char *> st;
    os::Getopt g(argc, argv, "w:sb", "width:=w,spaces=s,bytes=b");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'w') util::to_long(g.arg, &width);
        else if (c == 's') spaces = true;
        else if (c == 'b') bytes = true;
        else return 1;
    }
    (void)bytes;
    std::string o;
    int r = each_line("fold", operands(argc, argv, g.ind), [&](const std::string &l, bool nl, const std::string &) {
        std::string s = l;
        while ((long long)s.size() > width) {
            size_t cut = (size_t)width;
            if (spaces) {
                size_t sp = s.rfind(' ', width - 1);
                if (sp != std::string::npos && sp > 0) cut = sp + 1;
            }
            o += s.substr(0, cut) + "\n";
            s = s.substr(cut);
        }
        o += s;
        if (nl) o += "\n";
        return true;
    });
    out(o);
    return r;
}

DCMD(fmt, 8, "simple optimal text formatter")
{
    long long width = 75;
    os::Getopt g(argc, argv, "w:su", "width:=w");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'w') util::to_long(g.arg, &width);
        else if (c == '?') return 1;
    }
    std::string o, line;
    auto flushp = [&]() { if (!line.empty()) { o += line + "\n"; line.clear(); } };
    int r = each_line("fmt", operands(argc, argv, g.ind), [&](const std::string &l, bool, const std::string &) {
        if (util::trim(l).empty()) { flushp(); o += "\n"; return true; }
        for (auto &w : util::split_ws(l)) {
            if (!line.empty() && (long long)(line.size() + 1 + w.size()) > width) flushp();
            line += (line.empty() ? "" : " ") + w;
        }
        return true;
    });
    flushp();
    out(o);
    return r;
}

DCMD(expand, 6, "convert tabs to spaces")
{
    int tab = 8;
    bool initial = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-t") && i + 1 < argc) tab = atoi(argv[++i]);
        else if (!strncmp(argv[i], "-t", 2)) tab = atoi(argv[i] + 2);
        else if (!strcmp(argv[i], "-i")) initial = true;
    }
    std::vector<std::string> ops;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1]) { if (!strcmp(argv[i], "-t")) i++; continue; }
        ops.push_back(argv[i]);
    }
    if (tab < 1) tab = 8;
    std::string o;
    int r = each_line("expand", ops, [&](const std::string &l, bool nl, const std::string &) {
        int col = 0;
        bool lead = true;
        for (char ch : l) {
            if (ch == '\t' && (!initial || lead)) { int n = tab - col % tab; o += std::string(n, ' '); col += n; continue; }
            if (ch != ' ' && ch != '\t') lead = false;
            o += ch;
            col++;
        }
        if (nl) o += "\n";
        return true;
    });
    out(o);
    return r;
}

DCMD(unexpand, 6, "convert spaces to tabs")
{
    int tab = 8;
    bool all = false;
    std::vector<std::string> ops;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-a")) all = true;
        else if (!strcmp(argv[i], "-t") && i + 1 < argc) { tab = atoi(argv[++i]); all = true; }
        else ops.push_back(argv[i]);
    }
    std::string o;
    int r = each_line("unexpand", ops, [&](const std::string &l, bool nl, const std::string &) {
        std::string res;
        size_t i = 0;
        int col = 0;
        bool lead = true;
        while (i < l.size()) {
            if (l[i] == ' ' && (all || lead)) {
                size_t j = i;
                int c2 = col;
                while (j < l.size() && l[j] == ' ') { j++; c2++; if (c2 % tab == 0) break; }
                if (c2 % tab == 0 && j - i > 1) { res += '\t'; col = c2; i = j; continue; }
                res += l.substr(i, j - i);
                col = c2;
                i = j;
                continue;
            }
            if (l[i] != ' ') lead = false;
            res += l[i];
            col = l[i] == '\t' ? (col / tab + 1) * tab : col + 1;
            i++;
        }
        o += res;
        if (nl) o += "\n";
        return true;
    });
    out(o);
    return r;
}

DCMD(column, 10, "columnate lists")
{
    bool table = false;
    std::string sep = " \t", osep = "  ";
    bool rowsfirst = false;
    int width = term_cols();
    os::Getopt g(argc, argv, "ts:o:xc:nN:R:", "table=t,separator:=s,output-separator:=o,fillrows=x");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 't') table = true;
        else if (c == 's') sep = g.arg;
        else if (c == 'o') osep = g.arg;
        else if (c == 'x') rowsfirst = true;
        else if (c == 'c') width = atoi(g.arg);
        else if (c == '?') return 1;
    }
    std::vector<std::string> lines;
    int r = each_line("column", operands(argc, argv, g.ind), [&](const std::string &l, bool, const std::string &) {
        if (!util::trim(l).empty()) lines.push_back(l);
        return true;
    });
    std::string o;
    if (table) {
        std::vector<std::vector<std::string>> rows;
        std::vector<size_t> w;
        for (auto &l : lines) {
            std::vector<std::string> cells;
            size_t i = 0;
            while (i < l.size()) {
                while (i < l.size() && sep.find(l[i]) != std::string::npos && sep.size() > 1) i++;
                size_t j = i;
                while (j < l.size() && sep.find(l[j]) == std::string::npos) j++;
                cells.push_back(l.substr(i, j - i));
                i = j + (j < l.size() && sep.size() == 1 ? 1 : 0);
                if (sep.size() == 1 && j < l.size() && j + 1 == l.size()) cells.push_back("");
            }
            for (size_t k = 0; k < cells.size(); k++) {
                if (w.size() <= k) w.push_back(0);
                w[k] = std::max(w[k], (size_t)util::utf8_width(cells[k]));
            }
            rows.push_back(cells);
        }
        for (auto &row : rows) {
            std::string line;
            for (size_t k = 0; k < row.size(); k++) {
                line += row[k];
                if (k + 1 < row.size()) line += std::string(w[k] - util::utf8_width(row[k]), ' ') + osep;
            }
            o += line + "\n";
        }
        out(o);
        return r;
    }
    if (lines.empty()) return r;
    size_t maxw = 0;
    for (auto &l : lines) maxw = std::max(maxw, (size_t)util::utf8_width(l));
    int colw = (int)((maxw + 8) / 8 * 8);
    int per = std::max(1, width / colw);
    int rows = ((int)lines.size() + per - 1) / per;
    for (int rr = 0; rr < rows; rr++) {
        std::string line;
        for (int k = 0; k < per; k++) {
            int idx = rowsfirst ? rr * per + k : k * rows + rr;
            if (idx >= (int)lines.size()) break;
            std::string cell = lines[idx];
            int next = rowsfirst ? idx + 1 : idx + rows;
            if (k + 1 < per && next < (int)lines.size()) {
                int w = util::utf8_width(cell);
                while (w < colw) { cell += '\t'; w = (w / 8 + 1) * 8; }
            }
            line += cell;
        }
        o += line + "\n";
    }
    out(o);
    return r;
}

DCMD(comm, 8, "compare two sorted files line by line")
{
    bool s1 = false, s2 = false, s3 = false;
    std::string od = "\t";
    int i = 1;
    for (; i < argc && argv[i][0] == '-' && argv[i][1]; i++) {
        std::string a = argv[i];
        if (!a.compare(0, 19, "--output-delimiter=")) { od = a.substr(19); continue; }
        for (size_t k = 1; k < a.size(); k++) {
            if (a[k] == '1') s1 = true;
            else if (a[k] == '2') s2 = true;
            else if (a[k] == '3') s3 = true;
        }
    }
    if (argc - i != 2) { eprintf("comm: missing operand\n"); return 1; }
    os::FileP fa, fb;
    if (!open_in("comm", argv[i], &fa) || !open_in("comm", argv[i + 1], &fb)) return 1;
    os::Reader ra(fa), rb(fb);
    std::string a, b, o;
    bool ha = ra.getline(a), hb = rb.getline(b);
    while (ha || hb) {
        if (ha && (!hb || a < b)) { if (!s1) o += a + "\n"; ha = ra.getline(a); }
        else if (hb && (!ha || b < a)) { if (!s2) o += (s1 ? "" : od) + b + "\n"; hb = rb.getline(b); }
        else { if (!s3) o += (s1 ? "" : od) + (s2 ? "" : od) + a + "\n"; ha = ra.getline(a); hb = rb.getline(b); }
        if (o.size() > 2048) { out(o); o.clear(); }
    }
    out(o);
    return 0;
}

DCMD(join, 10, "join lines of two files on a common field")
{
    long long f1 = 1, f2 = 1;
    char t = 0;
    bool icase = false;
    int unpaired = 0;
    os::Getopt g(argc, argv, "1:2:j:t:ia:", "ignore-case=i");
    int c;
    while ((c = g.next()) != -1) {
        if (c == '1') util::to_long(g.arg, &f1);
        else if (c == '2') util::to_long(g.arg, &f2);
        else if (c == 'j') { util::to_long(g.arg, &f1); f2 = f1; }
        else if (c == 't') t = g.arg[0];
        else if (c == 'i') icase = true;
        else if (c == 'a') unpaired |= atoi(g.arg);
        else return 1;
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.size() != 2) { eprintf("join: missing operand\n"); return 1; }
    auto fields = [&](const std::string &l) { return t ? util::split(l, t) : util::split_ws(l); };
    std::vector<std::vector<std::string>> A, B;
    if (each_line("join", {ops[0]}, [&](const std::string &l, bool, const std::string &) { A.push_back(fields(l)); return true; })) return 1;
    if (each_line("join", {ops[1]}, [&](const std::string &l, bool, const std::string &) { B.push_back(fields(l)); return true; })) return 1;
    std::string sep = t ? std::string(1, t) : " ";
    auto key = [&](const std::vector<std::string> &v, long long f) { std::string k = f - 1 < (long long)v.size() ? v[f - 1] : ""; return icase ? util::lower(k) : k; };
    std::string o;
    std::vector<bool> usedB(B.size(), false);
    for (auto &a : A) {
        bool m = false;
        for (size_t j = 0; j < B.size(); j++) {
            if (key(a, f1) != key(B[j], f2)) continue;
            m = true;
            usedB[j] = true;
            std::string line = key(a, f1);
            for (size_t k = 0; k < a.size(); k++) if ((long long)k != f1 - 1) line += sep + a[k];
            for (size_t k = 0; k < B[j].size(); k++) if ((long long)k != f2 - 1) line += sep + B[j][k];
            o += line + "\n";
        }
        if (!m && (unpaired & 1)) o += util::join(a, sep) + "\n";
    }
    if (unpaired & 2)
        for (size_t j = 0; j < B.size(); j++) if (!usedB[j]) o += util::join(B[j], sep) + "\n";
    out(o);
    return 0;
}

// ---------------------------------------------------------------- diff / cmp
static std::vector<std::string> lines_of(const std::string &d)
{
    std::vector<std::string> v = util::split(d, '\n');
    if (!d.empty() && d.back() == '\n') v.pop_back();
    if (d.empty()) v.clear();
    return v;
}

DCMD(diff, 16, "compare files line by line")
{
    bool unified = false, brief = false, icase = false, ignore_ws = false, ignore_all_ws = false, side = false, rec = false, color = false;
    long long ctx = 3;
    os::Getopt g(argc, argv, "uU:qiwbyrcN", "unified=u,brief=q,ignore-case=i,ignore-all-space=w,ignore-space-change=b,side-by-side=y,recursive=r,color::=#300,new-file=N");
    int c;
    while ((c = g.next()) != -1) {
        switch (c) {
            case 'u': unified = true; break;
            case 'U': unified = true; util::to_long(g.arg, &ctx); break;
            case 'q': brief = true; break;
            case 'i': icase = true; break;
            case 'w': ignore_all_ws = true; break;
            case 'b': ignore_ws = true; break;
            case 'y': side = true; break;
            case 'r': rec = true; break;
            case 'c': unified = true; break;
            case 'N': break;
            case 300: color = !g.arg || strcmp(g.arg, "never"); if (g.arg && !strcmp(g.arg, "auto")) color = os::isatty(1); break;
            default: return 2;
        }
    }
    (void)rec;
    auto ops = operands(argc, argv, g.ind);
    if (ops.size() != 2) { eprintf("diff: missing operand after '%s'\ndiff: Try 'diff --help' for more information.\n", ops.empty() ? "diff" : ops[0].c_str()); return 2; }
    std::string a = ops[0], b = ops[1];
    if (vfs::isdir(b) && !vfs::isdir(a)) b = vfs::join(b, vfs::basename(a));
    if (vfs::isdir(a) && !vfs::isdir(b)) a = vfs::join(a, vfs::basename(b));
    std::string da, db;
    if (!slurp("diff", a, &da) || !slurp("diff", b, &db)) return 2;
    auto la = lines_of(da), lb = lines_of(db);
    auto norm = [&](std::string s) {
        if (icase) s = util::lower(s);
        if (ignore_all_ws) { std::string o; for (char ch : s) if (!isspace((unsigned char)ch)) o += ch; return o; }
        if (ignore_ws) { std::string o; bool sp = false; for (char ch : s) { if (isspace((unsigned char)ch)) { sp = true; continue; } if (sp && !o.empty()) o += ' '; sp = false; o += ch; } return o; }
        return s;
    };
    size_t n = la.size(), m = lb.size();
    if ((long long)n * (long long)m > 4000000) { eprintf("diff: files too large to compare here (%zu x %zu lines)\n", n, m); return 2; }
    // LCS table (lengths), row by row of suffixes
    std::vector<std::vector<uint16_t>> L(n + 1, std::vector<uint16_t>(m + 1, 0));
    std::vector<std::string> na(n), nb(m);
    for (size_t i = 0; i < n; i++) na[i] = norm(la[i]);
    for (size_t j = 0; j < m; j++) nb[j] = norm(lb[j]);
    for (size_t i = n; i-- > 0;)
        for (size_t j = m; j-- > 0;) L[i][j] = na[i] == nb[j] ? L[i + 1][j + 1] + 1 : std::max(L[i + 1][j], L[i][j + 1]);
    // edit script: ' ', '-', '+'
    struct Op { char k; size_t i, j; };
    std::vector<Op> ops2;
    size_t i = 0, j = 0;
    while (i < n || j < m) {
        if (i < n && j < m && na[i] == nb[j]) { ops2.push_back({' ', i, j}); i++, j++; }
        else if (j < m && (i >= n || L[i][j + 1] >= L[i + 1][j])) { ops2.push_back({'+', i, j}); j++; }
        else { ops2.push_back({'-', i, j}); i++; }
    }
    bool differ = false;
    for (auto &o : ops2) if (o.k != ' ') differ = true;
    bool noeol_a = !da.empty() && da.back() != '\n', noeol_b = !db.empty() && db.back() != '\n';
    if (!differ && noeol_a == noeol_b) return 0;
    if (brief) { os::printf("Files %s and %s differ\n", a.c_str(), b.c_str()); return 1; }
    std::string o;
    const char *R = color ? "\033[31m" : "", *G = color ? "\033[32m" : "", *C = color ? "\033[36m" : "", *Z = color ? "\033[0m" : "", *B = color ? "\033[1m" : "";
    if (side) {
        int w = (term_cols() - 3) / 2;
        for (auto &x : ops2) {
            std::string l = x.k == '+' ? "" : la[x.i], r = x.k == '-' ? "" : lb[x.j];
            if ((int)l.size() > w) l = l.substr(0, w);
            if ((int)r.size() > w) r = r.substr(0, w);
            char mark = x.k == ' ' ? ' ' : x.k == '+' ? '>' : '<';
            if (x.k != ' ') {}
            o += l + std::string(w - util::utf8_width(l), ' ') + " " + mark + " " + r + "\n";
        }
        out(o);
        return 1;
    }
    if (unified) {
        vfs::Stat sa, sb;
        vfs::stat(a, &sa);
        vfs::stat(b, &sb);
        auto ts = [](time_t t) { struct tm tm; localtime_r(&t, &tm); char bb[64]; strftime(bb, sizeof bb, "%Y-%m-%d %H:%M:%S.000000000 %z", &tm); return std::string(bb); };
        o += os::format("%s--- %s\t%s%s\n%s+++ %s\t%s%s\n", B, a.c_str(), ts(sa.mtime).c_str(), Z, B, b.c_str(), ts(sb.mtime).c_str(), Z);
        size_t k = 0;
        while (k < ops2.size()) {
            while (k < ops2.size() && ops2[k].k == ' ') k++;
            if (k >= ops2.size()) break;
            size_t start = k >= (size_t)ctx ? k - ctx : 0;
            size_t end = k;
            // extend while changes are within 2*ctx
            for (;;) {
                while (end < ops2.size() && ops2[end].k != ' ') end++;
                size_t q = end;
                while (q < ops2.size() && ops2[q].k == ' ' && q - end < (size_t)(2 * ctx)) q++;
                if (q < ops2.size() && ops2[q].k != ' ') { end = q; continue; }
                end = std::min(ops2.size(), end + (size_t)ctx);
                break;
            }
            size_t as = 0, ac = 0, bs = 0, bc = 0;
            bool first_a = true, first_b = true;
            for (size_t q = start; q < end; q++) {
                if (ops2[q].k != '+') { if (first_a) { as = ops2[q].i + 1; first_a = false; } ac++; }
                if (ops2[q].k != '-') { if (first_b) { bs = ops2[q].j + 1; first_b = false; } bc++; }
            }
            if (first_a) as = ops2[start].i;
            if (first_b) bs = ops2[start].j;
            auto range = [](size_t s, size_t c) { return c == 1 ? std::to_string(s) : std::to_string(s) + "," + std::to_string(c); };
            o += os::format("%s@@ -%s +%s @@%s\n", C, range(as, ac).c_str(), range(bs, bc).c_str(), Z);
            for (size_t q = start; q < end; q++) {
                auto &x = ops2[q];
                if (x.k == ' ') o += " " + la[x.i] + "\n";
                else if (x.k == '-') { o += std::string(R) + "-" + la[x.i] + Z + "\n"; if (x.i + 1 == n && noeol_a) o += "\\ No newline at end of file\n"; }
                else { o += std::string(G) + "+" + lb[x.j] + Z + "\n"; if (x.j + 1 == m && noeol_b) o += "\\ No newline at end of file\n"; }
            }
            k = end;
        }
        out(o);
        return 1;
    }
    // normal format: 3c3, 5d4, 7a8
    size_t k = 0;
    while (k < ops2.size()) {
        if (ops2[k].k == ' ') { k++; continue; }
        size_t s = k;
        while (k < ops2.size() && ops2[k].k != ' ') k++;
        std::vector<size_t> del, add;
        for (size_t q = s; q < k; q++) (ops2[q].k == '-' ? del : add).push_back(ops2[q].k == '-' ? ops2[q].i : ops2[q].j);
        auto rng = [](const std::vector<size_t> &v) { return v.size() == 1 ? std::to_string(v[0] + 1) : std::to_string(v.front() + 1) + "," + std::to_string(v.back() + 1); };
        if (!del.empty() && !add.empty()) o += rng(del) + "c" + rng(add) + "\n";
        else if (!del.empty()) o += rng(del) + "d" + std::to_string(ops2[s].j) + "\n";
        else o += std::to_string(ops2[s].i) + "a" + rng(add) + "\n";
        for (size_t x : del) o += std::string(R) + "< " + la[x] + Z + "\n";
        if (!del.empty() && !add.empty()) o += "---\n";
        for (size_t x : add) o += std::string(G) + "> " + lb[x] + Z + "\n";
    }
    out(o);
    return 1;
}

DCMD(cmp, 8, "compare two files byte by byte")
{
    bool silent = false, verbose = false, print = false;
    os::Getopt g(argc, argv, "slb", "silent=s,quiet=s,verbose=l,print-bytes=b");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 's') silent = true;
        else if (c == 'l') verbose = true;
        else if (c == 'b') print = true;
        else return 2;
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.size() < 1) { eprintf("cmp: missing operand\n"); return 2; }
    if (ops.size() == 1) ops.push_back("-");
    std::string a, b;
    if (!slurp("cmp", ops[0], &a) || !slurp("cmp", ops[1], &b)) return 2;
    size_t n = std::min(a.size(), b.size());
    long line = 1;
    bool diff = false;
    for (size_t i = 0; i < n; i++) {
        if (a[i] != b[i]) {
            diff = true;
            if (silent) return 1;
            if (verbose) { os::printf("%zu %3o %3o\n", i + 1, (unsigned char)a[i], (unsigned char)b[i]); continue; }
            if (print) os::printf("%s %s differ: byte %zu, line %ld is %3o %c %3o %c\n", ops[0].c_str(), ops[1].c_str(), i + 1, line, (unsigned char)a[i], isprint((unsigned char)a[i]) ? a[i] : '?', (unsigned char)b[i], isprint((unsigned char)b[i]) ? b[i] : '?');
            else os::printf("%s %s differ: byte %zu, line %ld\n", ops[0].c_str(), ops[1].c_str(), i + 1, line);
            return 1;
        }
        if (a[i] == '\n') line++;
    }
    if (a.size() != b.size()) {
        if (!silent) eprintf("cmp: EOF on %s after byte %zu, line %ld\n", a.size() < b.size() ? ops[0].c_str() : ops[1].c_str(), n, line - (n && a[n - 1] == '\n' ? 1 : 0));
        return 1;
    }
    return diff ? 1 : 0;
}

// ---------------------------------------------------------------- binary views
DCMD(strings, 8, "print the sequences of printable characters in files")
{
    long long min = 4;
    char radix = 0;
    bool fname = false;
    std::vector<char *> st;
    os::Getopt g(argc, argv, "n:t:afe:", "bytes:=n,radix:=t,all=a,print-file-name=f,encoding:=e");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'n') util::to_long(g.arg, &min);
        else if (c == 't') radix = g.arg[0];
        else if (c == 'f') fname = true;
        else if (c == 'a' || c == 'e') {}
        else return 1;
    }
    auto ops = operands(argc, argv, g.ind);
    if (ops.empty()) ops.push_back("-");
    int r = 0;
    for (auto &p : ops) {
        os::FileP f;
        if (!open_in("strings", p, &f)) { r = 1; continue; }
        std::string cur, o;
        uint64_t off = 0, start = 0;
        char b[512];
        long n;
        auto emit = [&]() {
            if ((long long)cur.size() >= min) {
                if (fname) o += p + ": ";
                if (radix == 'x') o += os::format("%7llx ", (unsigned long long)start);
                else if (radix == 'd') o += os::format("%7llu ", (unsigned long long)start);
                else if (radix == 'o') o += os::format("%7llo ", (unsigned long long)start);
                o += cur + "\n";
            }
            cur.clear();
        };
        while ((n = f->read(b, sizeof b)) > 0) {
            for (long k = 0; k < n; k++, off++) {
                unsigned char ch = (unsigned char)b[k];
                if (isprint(ch) || ch == '\t') { if (cur.empty()) start = off; cur += (char)ch; }
                else emit();
            }
            if (o.size() > 2048) { out(o); o.clear(); }
            if (stop()) return 130;
        }
        emit();
        out(o);
    }
    return r;
}

DCMD(xxd, 10, "make a hex dump or do the reverse")
{
    bool rev = false, plain = false, upper = false, bin = false, inc = false;
    long long cols = 16, group = 2, len = -1, seek = 0;
    std::vector<std::string> ops;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-r" || a == "-revert") rev = true;
        else if (a == "-p" || a == "-ps" || a == "-plain" || a == "-postscript") plain = true;
        else if (a == "-u") upper = true;
        else if (a == "-b" || a == "-bits") { bin = true; cols = 6; group = 1; }
        else if (a == "-i" || a == "-include") inc = true;
        else if ((a == "-c" || a == "-cols") && i + 1 < argc) cols = atoll(argv[++i]);
        else if ((a == "-g" || a == "-groupsize") && i + 1 < argc) group = atoll(argv[++i]);
        else if ((a == "-l" || a == "-len") && i + 1 < argc) parse_size(argv[++i], &len);
        else if ((a == "-s" || a == "-seek") && i + 1 < argc) parse_size(argv[++i], &seek);
        else if (a[0] == '-' && a.size() > 1) { eprintf("xxd: unknown option %s\n", a.c_str()); return 1; }
        else ops.push_back(a);
    }
    std::string in = ops.empty() ? "-" : ops[0];
    std::string data;
    if (!slurp("xxd", in, &data)) return 2;
    std::string o;
    if (rev) {
        std::string bytes;
        for (auto &l : util::split(data, '\n')) {
            std::string hex = l;
            if (!plain) {
                size_t colon = l.find(':');
                if (colon == std::string::npos) continue;
                hex = l.substr(colon + 1);
                size_t dbl = hex.find("  ");
                if (dbl != std::string::npos) hex = hex.substr(0, dbl);
            }
            int nib = -1;
            for (char ch : hex) {
                int v = isdigit((unsigned char)ch) ? ch - '0' : (tolower(ch) >= 'a' && tolower(ch) <= 'f') ? tolower(ch) - 'a' + 10 : -1;
                if (v < 0) continue;
                if (nib < 0) nib = v;
                else { bytes += (char)(nib << 4 | v); nib = -1; }
            }
        }
        if (ops.size() > 1) return vfs::write_file(ops[1], bytes) ? 1 : 0;
        os::outn(bytes.data(), bytes.size());
        return 0;
    }
    if (seek > 0) data = seek < (long long)data.size() ? data.substr(seek) : "";
    if (len >= 0 && len < (long long)data.size()) data.resize(len);
    const char *hx = upper ? "%02X" : "%02x";
    if (plain) {
        for (size_t i = 0; i < data.size(); i++) {
            o += os::format(hx, (unsigned char)data[i]);
            if ((i + 1) % 30 == 0) o += "\n";
        }
        if (data.size() % 30) o += "\n";
    } else if (inc) {
        std::string name = in == "-" ? "stdin" : in;
        for (auto &ch : name) if (!isalnum((unsigned char)ch)) ch = '_';
        o += "unsigned char " + name + "[] = {\n";
        for (size_t i = 0; i < data.size(); i++) {
            if (i % 12 == 0) o += "  ";
            o += os::format("0x%02x", (unsigned char)data[i]);
            if (i + 1 < data.size()) o += i % 12 == 11 ? ",\n" : ", ";
        }
        o += "\n};\nunsigned int " + name + "_len = " + std::to_string(data.size()) + ";\n";
    } else {
        if (cols < 1) cols = 16;
        for (size_t off = 0; off < data.size(); off += cols) {
            o += os::format("%08zx: ", off + (size_t)seek);
            std::string ascii;
            int printed = 0;
            for (long long k = 0; k < cols; k++) {
                if (off + k < data.size()) {
                    unsigned char ch = (unsigned char)data[off + k];
                    if (bin) { for (int bt = 7; bt >= 0; bt--) o += (ch >> bt & 1) ? '1' : '0'; printed += 8; }
                    else { o += os::format(hx, ch); printed += 2; }
                    ascii += isprint(ch) ? (char)ch : '.';
                } else { int w = bin ? 8 : 2; o += std::string(w, ' '); printed += w; }
                if (group > 0 && (k + 1) % group == 0) { o += ' '; printed++; }
            }
            o += " " + ascii + "\n";
            if (o.size() > 2048) { out(o); o.clear(); if (stop()) return 130; }
        }
    }
    out(o);
    return 0;
}

DCMD(hexdump, 10, "display file contents in hexadecimal, decimal, octal, or ascii")
{
    bool canon = false;
    long long len = -1, skip = 0;
    std::vector<std::string> ops;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-C" || a == "--canonical") canon = true;
        else if (a == "-n" && i + 1 < argc) parse_size(argv[++i], &len);
        else if (a == "-s" && i + 1 < argc) parse_size(argv[++i], &skip);
        else if (a == "-x" || a == "-v") {}
        else ops.push_back(a);
    }
    if (ops.empty()) ops.push_back("-");
    std::string data;
    for (auto &p : ops) {
        std::string d;
        if (!slurp("hexdump", p, &d)) return 1;
        data += d;
    }
    if (skip) data = skip < (long long)data.size() ? data.substr(skip) : "";
    if (len >= 0 && len < (long long)data.size()) data.resize(len);
    std::string o, prevline;
    bool star = false;
    for (size_t off = 0; off < data.size(); off += 16) {
        std::string chunk = data.substr(off, 16);
        if (chunk == prevline && chunk.size() == 16 && off + 16 < data.size()) {
            if (!star) { o += "*\n"; star = true; }
            continue;
        }
        star = false;
        prevline = chunk;
        if (canon) {
            o += os::format("%08zx  ", off + (size_t)skip);
            std::string asc;
            for (int k = 0; k < 16; k++) {
                if (k < (int)chunk.size()) { o += os::format("%02x ", (unsigned char)chunk[k]); asc += isprint((unsigned char)chunk[k]) ? chunk[k] : '.'; }
                else o += "   ";
                if (k == 7) o += " ";
            }
            o += " |" + asc + "|\n";
        } else {
            o += os::format("%07zx", off + (size_t)skip);
            for (size_t k = 0; k < chunk.size(); k += 2) {
                unsigned v = (unsigned char)chunk[k] | (k + 1 < chunk.size() ? (unsigned char)chunk[k + 1] << 8 : 0);
                o += os::format(" %04x", v);
            }
            o += "\n";
        }
        if (o.size() > 2048) { out(o); o.clear(); if (stop()) return 130; }
    }
    o += canon ? os::format("%08zx\n", data.size() + (size_t)skip) : os::format("%07zx\n", data.size() + (size_t)skip);
    out(o);
    return 0;
}

DCMD(od, 10, "dump files in octal and other formats")
{
    std::string type = "o2";
    char addr = 'o';
    bool chars = false;
    std::vector<std::string> ops;
    for (int i = 1; i < argc; i++) {
        std::string a = argv[i];
        if (a == "-c") { chars = true; }
        else if (a == "-x") type = "x2";
        else if (a == "-d") type = "u2";
        else if (a == "-b") type = "o1";
        else if (a == "-t" && i + 1 < argc) { type = argv[++i]; if (type[0] == 'c') chars = true; }
        else if (!a.compare(0, 2, "-t")) { type = a.substr(2); if (type[0] == 'c') chars = true; }
        else if (a == "-A" && i + 1 < argc) addr = argv[++i][0];
        else if (!a.compare(0, 2, "-A")) addr = a[2];
        else if (a == "-An") addr = 'n';
        else if (a == "-v") {}
        else ops.push_back(a);
    }
    if (ops.empty()) ops.push_back("-");
    std::string data;
    for (auto &p : ops) {
        std::string d;
        if (!slurp("od", p, &d)) return 1;
        data += d;
    }
    char kind = type[0];
    int size = type.size() > 1 ? atoi(type.c_str() + 1) : (kind == 'x' || kind == 'o' || kind == 'd' || kind == 'u' ? 2 : 1);
    if (size != 1 && size != 2 && size != 4 && size != 8) size = 2;
    std::string o;
    auto address = [&](size_t off) -> std::string {
        if (addr == 'n') return "";
        if (addr == 'x') return os::format("%06zx", off);
        if (addr == 'd') return os::format("%07zu", off);
        return os::format("%07zo", off);
    };
    for (size_t off = 0; off < data.size(); off += 16) {
        o += address(off);
        for (size_t k = off; k < off + 16 && k < data.size(); k += chars ? 1 : size) {
            if (chars) {
                unsigned char ch = (unsigned char)data[k];
                const char *esc = ch == 0 ? "\\0" : ch == '\n' ? "\\n" : ch == '\t' ? "\\t" : ch == '\r' ? "\\r" : ch == '\a' ? "\\a" : ch == '\b' ? "\\b" : ch == '\f' ? "\\f" : ch == '\v' ? "\\v" : nullptr;
                if (esc) o += os::format("%4s", esc);
                else if (isprint(ch)) o += os::format("%4c", ch);
                else o += os::format(" %03o", ch);
                continue;
            }
            unsigned long long v = 0;
            for (int b = 0; b < size && k + b < data.size(); b++) v |= (unsigned long long)(unsigned char)data[k + b] << (8 * b);
            int w = size * (kind == 'o' ? 3 : kind == 'x' ? 2 : 3) + (kind == 'o' && size == 2 ? 0 : 0);
            if (kind == 'x') o += os::format(" %0*llx", size * 2, v);
            else if (kind == 'o') o += os::format(" %0*llo", size == 1 ? 3 : size == 2 ? 6 : size == 4 ? 11 : 22, v);
            else if (kind == 'd') {
                long long sv = size == 1 ? (int8_t)v : size == 2 ? (int16_t)v : size == 4 ? (int32_t)v : (long long)v;
                o += os::format(" %*lld", w + 1, sv);
            } else o += os::format(" %*llu", w + 1, v);
        }
        o += "\n";
        if (o.size() > 2048) { out(o); o.clear(); }
    }
    if (addr != 'n') o += address(data.size()) + "\n";
    out(o);
    return 0;
}

// ---------------------------------------------------------------- base64 / base32
static const char B64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
static int b64_main(int argc, char **argv, bool b32)
{
    const char *name = b32 ? "base32" : "base64";
    bool dec = false, ign = false;
    long long wrap = 76;
    os::Getopt g(argc, argv, "diw:", "decode=d,ignore-garbage=i,wrap:=w");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'd') dec = true;
        else if (c == 'i') ign = true;
        else if (c == 'w') util::to_long(g.arg, &wrap);
        else return 1;
    }
    std::string in = g.ind < argc ? argv[g.ind] : "-";
    std::string d;
    if (!slurp(name, in, &d)) return 1;
    std::string o;
    static const char B32[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    if (!dec) {
        std::string enc;
        if (b32) {
            for (size_t i = 0; i < d.size(); i += 5) {
                uint64_t v = 0;
                int n = (int)std::min<size_t>(5, d.size() - i);
                for (int k = 0; k < 5; k++) v = v << 8 | (k < n ? (unsigned char)d[i + k] : 0);
                int chars = (n * 8 + 4) / 5;
                for (int k = 0; k < 8; k++) enc += k < chars ? B32[(v >> (35 - 5 * k)) & 31] : '=';
            }
        } else {
            for (size_t i = 0; i < d.size(); i += 3) {
                unsigned v = (unsigned char)d[i] << 16 | (i + 1 < d.size() ? (unsigned char)d[i + 1] << 8 : 0) | (i + 2 < d.size() ? (unsigned char)d[i + 2] : 0);
                enc += B64[v >> 18 & 63];
                enc += B64[v >> 12 & 63];
                enc += i + 1 < d.size() ? B64[v >> 6 & 63] : '=';
                enc += i + 2 < d.size() ? B64[v & 63] : '=';
            }
        }
        if (wrap > 0)
            for (size_t i = 0; i < enc.size(); i += wrap) o += enc.substr(i, wrap) + "\n";
        else o = enc + "\n";
        if (enc.empty()) o = "";
        out(o);
        return 0;
    }
    int bits = 0;
    uint64_t acc = 0;
    for (char ch : d) {
        if (ch == '\n' || ch == '\r' || ch == ' ' || ch == '\t') continue;
        if (ch == '=') continue;
        const char *alpha = b32 ? B32 : B64;
        const char *p = strchr(alpha, b32 ? toupper((unsigned char)ch) : ch);
        if (!p || !ch) {
            if (ign) continue;
            eprintf("%s: invalid input\n", name);
            os::outn(o.data(), o.size());
            return 1;
        }
        acc = acc << (b32 ? 5 : 6) | (uint64_t)(p - alpha);
        bits += b32 ? 5 : 6;
        if (bits >= 8) { bits -= 8; o += (char)(acc >> bits & 0xff); }
    }
    os::outn(o.data(), o.size());
    return 0;
}
DCMD(base64, 8, "base64 encode/decode data and print to standard output") { return b64_main(argc, argv, false); }
DCMD(base32, 8, "base32 encode/decode data and print to standard output") { return b64_main(argc, argv, true); }

// ---------------------------------------------------------------- grep
namespace {
struct Grep {
    std::vector<util::Regex> res;
    std::vector<std::string> fixed;
    bool fixed_mode = false, icase = false, invert = false, count = false, list = false, nlist = false, number = false, quiet = false, word = false;
    bool line = false, only = false, nofile = false, withfile = false, rec = false, color = false, byte_off = false, silent_err = false, null_after = false;
    long long maxc = -1, after = 0, before = 0;
    std::vector<std::string> include, exclude, exclude_dir;
    int ret = 1;

    // matches in one line: (start, end) list
    bool find(const std::string &l, size_t from, size_t *so, size_t *eo) const
    {
        bool hit = false;
        size_t bs = 0, be = 0;
        if (fixed_mode) {
            for (auto &f : fixed) {
                size_t p = from;
                for (;;) {
                    size_t q;
                    if (icase) {
                        std::string ll = util::lower(l), ff = util::lower(f);
                        q = ll.find(ff, p);
                    } else q = l.find(f, p);
                    if (q == std::string::npos) break;
                    size_t e = q + f.size();
                    bool ok = true;
                    if (word) ok = (q == 0 || !(isalnum((unsigned char)l[q - 1]) || l[q - 1] == '_')) && (e >= l.size() || !(isalnum((unsigned char)l[e]) || l[e] == '_'));
                    if (line) ok = q == 0 && e == l.size();
                    if (ok) {
                        if (!hit || q < bs || (q == bs && e > be)) { bs = q; be = e; hit = true; }
                        break;
                    }
                    p = q + 1;
                }
            }
        } else {
            for (auto &r : res) {
                util::Match m;
                if (r.search(l.data(), l.size(), from, &m, from > 0)) {
                    size_t q = m.so[0], e = m.eo[0];
                    if (!hit || q < bs || (q == bs && e > be)) { bs = q; be = e; hit = true; }
                }
            }
        }
        if (hit) { *so = bs; *eo = be; }
        return hit;
    }
    bool matches(const std::string &l) const
    {
        size_t s, e;
        return find(l, 0, &s, &e);
    }
};
}  // namespace

static int grep_main(int argc, char **argv, int mode)   // 0 grep, 1 egrep, 2 fgrep
{
    Grep g;
    bool extended = mode == 1, perl = false;
    g.fixed_mode = mode == 2;
    std::vector<std::string> pats;
    bool have_pat = false;
    std::string color = "never";
    os::Getopt o(argc, argv, "EFGPivcl LnqswxohHrRe:f:m:A:B:C:bZaIUz0123456789",
                 "extended-regexp=E,fixed-strings=F,basic-regexp=G,perl-regexp=P,ignore-case=i,invert-match=v,count=c,files-with-matches=l,"
                 "files-without-match=L,line-number=n,quiet=q,silent=q,no-messages=s,word-regexp=w,line-regexp=x,only-matching=o,no-filename=h,"
                 "with-filename=H,recursive=r,dereference-recursive=R,regexp:=e,file:=f,max-count:=m,after-context:=A,before-context:=B,context:=C,"
                 "color::=#300,colour::=#300,include:=#301,exclude:=#302,exclude-dir:=#303,byte-offset=b,null=Z,text=a,binary-files:=#304,null-data=z");
    int c;
    std::string ctxnum;
    while ((c = o.next()) != -1) {
        switch (c) {
            case 'E': extended = true; g.fixed_mode = false; break;
            case 'F': g.fixed_mode = true; break;
            case 'G': extended = false; g.fixed_mode = false; break;
            case 'P': perl = true; extended = true; break;
            case 'i': g.icase = true; break;
            case 'v': g.invert = true; break;
            case 'c': g.count = true; break;
            case 'l': g.list = true; break;
            case 'L': g.nlist = true; break;
            case 'n': g.number = true; break;
            case 'q': g.quiet = true; break;
            case 's': g.silent_err = true; break;
            case 'w': g.word = true; break;
            case 'x': g.line = true; break;
            case 'o': g.only = true; break;
            case 'h': g.nofile = true; break;
            case 'H': g.withfile = true; break;
            case 'r': case 'R': g.rec = true; break;
            case 'e': pats.push_back(o.arg); have_pat = true; break;
            case 'f': {
                std::string d;
                if (!slurp("grep", o.arg, &d)) return 2;
                for (auto &l : util::split(d, '\n')) pats.push_back(l);
                if (!d.empty() && d.back() == '\n') pats.pop_back();
                have_pat = true;
                break;
            }
            case 'm': util::to_long(o.arg, &g.maxc); break;
            case 'A': util::to_long(o.arg, &g.after); break;
            case 'B': util::to_long(o.arg, &g.before); break;
            case 'C': util::to_long(o.arg, &g.after); g.before = g.after; break;
            case 300: color = o.arg ? o.arg : "auto"; break;
            case 301: g.include.push_back(o.arg); break;
            case 302: g.exclude.push_back(o.arg); break;
            case 303: g.exclude_dir.push_back(o.arg); break;
            case 'b': g.byte_off = true; break;
            case 'Z': g.null_after = true; break;
            case 'a': case 'I': case 'U': case 'z': case 304: break;
            default:
                if (c >= '0' && c <= '9') { ctxnum += (char)c; g.after = g.before = atoll(ctxnum.c_str()); break; }
                eprintf("Usage: grep [OPTION]... PATTERNS [FILE]...\nTry 'grep --help' for more information.\n");
                return 2;
        }
    }
    g.color = color_ok(color.c_str());
    int i = o.ind;
    if (!have_pat) {
        if (i >= argc) { eprintf("Usage: grep [OPTION]... PATTERNS [FILE]...\nTry 'grep --help' for more information.\n"); return 2; }
        for (auto &p : util::split(argv[i++], '\n')) pats.push_back(p);
    }
    if (g.fixed_mode) g.fixed = pats;
    else
        for (auto &p : pats) {
            std::string pat = p;
            if (perl) {
                // the common PCRE escapes map onto ERE + GNU extensions; lazy quantifiers become greedy
                std::string q;
                for (size_t k = 0; k < pat.size(); k++) {
                    if (pat[k] == '\\' && k + 1 < pat.size() && pat[k + 1] == 'd') { q += "[0-9]"; k++; continue; }
                    if (pat[k] == '\\' && k + 1 < pat.size() && pat[k + 1] == 'D') { q += "[^0-9]"; k++; continue; }
                    if ((pat[k] == '?' ) && k > 0 && (pat[k - 1] == '*' || pat[k - 1] == '+' || pat[k - 1] == '}')) continue;
                    q += pat[k];
                }
                pat = q;
            }
            if (g.word) pat = extended ? "\\b(" + pat + ")\\b" : "\\b\\(" + pat + "\\)\\b";
            if (g.line) pat = extended ? "^(" + pat + ")$" : "^\\(" + pat + "\\)$";
            util::Regex r;
            std::string err;
            if (!r.compile(pat, (extended ? util::RE_EXTENDED : 0) | (g.icase ? util::RE_ICASE : 0), &err)) {
                eprintf("grep: %s\n", err.c_str());
                return 2;
            }
            g.res.push_back(std::move(r));
        }
    std::vector<std::string> files = operands(argc, argv, i);
    if (files.empty()) files.push_back(g.rec ? "." : "-");
    bool show_names = g.withfile || (!g.nofile && (files.size() > 1 || g.rec));
    if (g.nofile) show_names = false;
    bool err = false;
    std::string outbuf;
    auto flush_out = [&]() { if (!outbuf.empty()) { out(outbuf); outbuf.clear(); } };
    const char *CF = g.color ? "\033[35m" : "", *CN = g.color ? "\033[32m" : "", *CS = g.color ? "\033[36m" : "", *CM = g.color ? "\033[01;31m" : "", *CZ = g.color ? "\033[m" : "";
    std::function<void(const std::string &, bool)> do_file = [&](const std::string &p, bool top) {
        if (g.quiet && g.ret == 0) return;
        vfs::Stat st;
        if (p != "-" && vfs::stat(p, &st) == 0 && st.isdir()) {
            if (!g.rec) { if (!g.silent_err) eprintf("grep: %s: Is a directory\n", p.c_str()); return; }
            std::string b = vfs::basename(p);
            for (auto &x : g.exclude_dir) if (!top && util::fnmatch(x.c_str(), b.c_str())) return;
            std::vector<std::string> names;
            if (vfs::list(p, names)) { if (!g.silent_err) eprintf("grep: %s: Permission denied\n", p.c_str()); err = true; return; }
            for (auto &n : names) {
                std::string c2 = p == "." && !top ? n : join_path(p == "." && top ? "" : p, n);
                if (p == "." && top) c2 = n;
                vfs::Stat cs;
                if (vfs::lstat(c2, &cs) == 0 && cs.islnk()) continue;
                do_file(c2, false);
                if (stop()) return;
            }
            return;
        }
        if (!top && !g.include.empty()) {
            bool ok = false;
            for (auto &x : g.include) if (util::fnmatch(x.c_str(), vfs::basename(p).c_str())) ok = true;
            if (!ok) return;
        }
        for (auto &x : g.exclude) if (util::fnmatch(x.c_str(), vfs::basename(p).c_str())) return;
        os::FileP f;
        if (p == "-") f = os::get(0);
        else {
            int e = vfs::open(p, os::RD, &f);
            if (e) { if (!g.silent_err) eprintf("grep: %s: %s\n", p.c_str(), os::errstr(e)); err = true; return; }
        }
        std::string name = p == "-" ? "(standard input)" : p;
        os::Reader rd(f);
        std::string l;
        long long ln = 0, cnt = 0, last_printed = 0;
        uint64_t off = 0;
        std::vector<std::pair<long long, std::string>> beforebuf;
        long long after_left = 0;
        bool binary = false, first = true;
        while (rd.getline(l)) {
            ln++;
            if (first) {
                first = false;
                if (l.find('\0') != std::string::npos) binary = true;
            }
            uint64_t this_off = off;
            off += l.size() + 1;
            bool m = g.matches(l) != g.invert;
            if (m) {
                g.ret = 0;
                cnt++;
                if (g.quiet) return;
                if (g.list || g.nlist) break;
                if (g.count) { if (g.maxc >= 0 && cnt >= g.maxc) break; continue; }
                if (binary) { flush_out(); os::printf("grep: %s: binary file matches\n", name.c_str()); return; }
                // context before
                if (last_printed && ln - (long long)beforebuf.size() > last_printed + 1 && (g.before || g.after)) outbuf += std::string(CS) + "--" + CZ + "\n";
                else if (!last_printed && cnt > 1 && (g.before || g.after) && !beforebuf.empty()) outbuf += std::string(CS) + "--" + CZ + "\n";
                for (auto &b : beforebuf) {
                    if (show_names) outbuf += std::string(CF) + name + CZ + CS + "-" + CZ;
                    if (g.number) outbuf += std::string(CN) + std::to_string(b.first) + CZ + CS + "-" + CZ;
                    outbuf += b.second + "\n";
                }
                beforebuf.clear();
                std::string pre;
                if (show_names) pre += std::string(CF) + name + CZ + CS + (g.null_after ? std::string(1, '\0') : ":") + CZ;
                if (g.number) pre += std::string(CN) + std::to_string(ln) + CZ + CS + ":" + CZ;
                if (g.byte_off) pre += std::to_string(this_off) + ":";
                if (g.only && !g.invert) {
                    size_t from = 0, so, eo;
                    while (from <= l.size() && g.find(l, from, &so, &eo)) {
                        if (eo == so) { from = so + 1; continue; }
                        outbuf += pre + CM + l.substr(so, eo - so) + CZ + "\n";
                        from = eo;
                    }
                } else if (g.color && !g.invert) {
                    std::string hl;
                    size_t from = 0, so, eo;
                    while (from <= l.size() && g.find(l, from, &so, &eo)) {
                        hl += l.substr(from, so - from);
                        if (eo == so) { if (so < l.size()) hl += l[so]; from = so + 1; continue; }
                        hl += std::string(CM) + l.substr(so, eo - so) + CZ;
                        from = eo;
                    }
                    if (from < l.size()) hl += l.substr(from);
                    outbuf += pre + hl + "\n";
                } else outbuf += pre + l + "\n";
                last_printed = ln;
                after_left = g.after;
                if (g.maxc >= 0 && cnt >= g.maxc) break;
            } else if (!g.count && !g.list && !g.nlist) {
                if (after_left > 0) {
                    if (show_names) outbuf += std::string(CF) + name + CZ + CS + "-" + CZ;
                    if (g.number) outbuf += std::string(CN) + std::to_string(ln) + CZ + CS + "-" + CZ;
                    outbuf += l + "\n";
                    after_left--;
                    last_printed = ln;
                } else if (g.before > 0) {
                    beforebuf.push_back({ln, l});
                    if ((long long)beforebuf.size() > g.before) beforebuf.erase(beforebuf.begin());
                }
            }
            if (outbuf.size() > 2048) flush_out();
            if (stop()) return;
        }
        if (g.count) outbuf += (show_names ? std::string(CF) + name + CZ + CS + ":" + CZ : "") + std::to_string(cnt) + "\n";
        if (g.list && cnt) outbuf += std::string(CF) + name + CZ + (g.null_after ? std::string(1, '\0') : "\n");
        if (g.nlist && !cnt) { outbuf += std::string(CF) + name + CZ + "\n"; }
        flush_out();
    };
    for (auto &f : files) {
        do_file(f, true);
        if (g.quiet && g.ret == 0) break;
    }
    flush_out();
    if (g.nlist) return g.ret == 0 ? 0 : 1;
    if (err && !(g.quiet && g.ret == 0)) return 2;
    return g.ret;
}
DCMD(grep, 12, "print lines that match patterns") { return grep_main(argc, argv, 0); }
DCMD(egrep, 12, "print lines that match extended regular expressions") { return grep_main(argc, argv, 1); }
DCMD(fgrep, 12, "print lines that match fixed strings") { return grep_main(argc, argv, 2); }

DCMD(shuf, 8, "generate random permutations")
{
    bool echo = false, repeat = false;
    long long count = -1;
    std::string range;
    os::Getopt g(argc, argv, "ei:n:r", "echo=e,input-range:=i,head-count:=n,repeat=r");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'e') echo = true;
        else if (c == 'i') range = g.arg;
        else if (c == 'n') util::to_long(g.arg, &count);
        else if (c == 'r') repeat = true;
        else return 1;
    }
    std::vector<std::string> items;
    if (!range.empty()) {
        size_t d = range.find('-');
        long long a = atoll(range.substr(0, d).c_str()), b = atoll(range.substr(d + 1).c_str());
        for (long long k = a; k <= b && items.size() < 1000000; k++) items.push_back(std::to_string(k));
    } else if (echo) items = operands(argc, argv, g.ind);
    else each_line("shuf", operands(argc, argv, g.ind), [&](const std::string &l, bool, const std::string &) { items.push_back(l); return true; });
    auto rnd = [](uint32_t n) { uint32_t r; port::random_bytes(&r, 4); return n ? r % n : 0; };
    std::string o;
    if (repeat) {
        if (items.empty()) return 0;
        for (long long k = 0; count < 0 || k < count; k++) {
            o += items[rnd((uint32_t)items.size())] + "\n";
            if (o.size() > 1024) { out(o); o.clear(); if (stop()) return 130; }
        }
        out(o);
        return 0;
    }
    for (size_t k = items.size(); k > 1; k--) std::swap(items[k - 1], items[rnd((uint32_t)k)]);
    for (size_t k = 0; k < items.size() && (count < 0 || (long long)k < count); k++) o += items[k] + "\n";
    out(o);
    return 0;
}

DCMD(split, 10, "split a file into pieces")
{
    long long lines = 1000, bytes = 0, nchunks = 0;
    int suffix = 2;
    bool numeric = false, verbose = false;
    os::Getopt g(argc, argv, "l:b:n:a:dx", "lines:=l,bytes:=b,number:=n,suffix-length:=a,numeric-suffixes=d,verbose=#300");
    int c;
    while ((c = g.next()) != -1) {
        if (c == 'l') util::to_long(g.arg, &lines);
        else if (c == 'b') parse_size(g.arg, &bytes);
        else if (c == 'n') util::to_long(g.arg, &nchunks);
        else if (c == 'a') suffix = atoi(g.arg);
        else if (c == 'd') numeric = true;
        else if (c == 300) verbose = true;
        else return 1;
    }
    auto ops = operands(argc, argv, g.ind);
    std::string in = ops.size() > 0 ? ops[0] : "-", prefix = ops.size() > 1 ? ops[1] : "x";
    std::string d;
    if (!slurp("split", in, &d)) return 1;
    int idx = 0;
    auto name = [&]() {
        std::string s;
        int v = idx++;
        for (int k = 0; k < suffix; k++) { s.insert(s.begin(), numeric ? (char)('0' + v % 10) : (char)('a' + v % 26)); v /= numeric ? 10 : 26; }
        return prefix + s;
    };
    auto write = [&](const std::string &part) {
        std::string n = name();
        if (verbose) os::printf("creating file '%s'\n", n.c_str());
        vfs::write_file(n, part);
    };
    if (nchunks > 0) {
        size_t per = (d.size() + nchunks - 1) / nchunks;
        for (long long k = 0; k < nchunks; k++) write(d.substr(std::min(d.size(), (size_t)k * per), per));
        return 0;
    }
    if (bytes > 0) {
        for (size_t k = 0; k < d.size(); k += bytes) write(d.substr(k, bytes));
        return 0;
    }
    std::string part;
    long long n = 0;
    for (size_t k = 0; k < d.size(); k++) {
        part += d[k];
        if (d[k] == '\n' && ++n == lines) { write(part); part.clear(); n = 0; }
    }
    if (!part.empty()) write(part);
    return 0;
}
