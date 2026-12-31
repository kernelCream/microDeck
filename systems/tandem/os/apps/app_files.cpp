// The file manager: the card, the home folder and the whole system, with copying in the background.
#include "wm.h"
#include "fsops.h"
#include "core1.h"
#include "os.h"
#include "port.h"
#include "util.h"
#include "vfs.h"
#include <string.h>
#include <time.h>
#include <algorithm>

using namespace wm;

namespace {
std::mutex g_mx;                  // files cut or copied, for every Files window
std::vector<std::string> g_clip;
bool g_cut;

struct Entry { std::string name; vfs::Stat st; bool marked = false; };

Icon icon_of(const std::string &name, const vfs::Stat &s)
{
    if (s.isdir()) return I_FILES;
    std::string e = name.rfind('.') == std::string::npos ? "" : util::lower(name.substr(name.rfind('.') + 1));
    for (auto x : {"png", "jpg", "jpeg", "bmp", "gif"}) if (e == x) return I_IMAGE;
    for (auto x : {"wav", "mp3", "grv", "mid"}) if (e == x) return I_MUSIC;
    for (auto x : {"txt", "md", "conf", "log", "csv", "json", "ini", "py", "c", "h", "cpp", "gpx"}) if (e == x) return I_TEXT;
    for (auto x : {"zip", "gz", "tar", "tdk"}) if (e == x) return I_ARCHIVE;
    if (e == "sh" || (s.mode & 0111 && !s.size)) return I_TERMINAL;
    if (e == "pcap") return I_PACKETS;
    return I_FILE;
}
Color color_of(Icon i)
{
    const uint32_t c = i == I_FILES ? 0x4F9BFF : i == I_IMAGE ? 0xFF5FA2 : i == I_MUSIC ? 0x9B7BFF : i == I_ARCHIVE ? 0xFFB02E : i == I_TERMINAL ? 0x3CCB5A : i == I_PACKETS ? 0x19C2B4 : 0;
    return !c ? th.dim : th.dark ? hex(c) : mix(hex(c), 0, 6);
}
std::string when(time_t t)
{
    if (t < 1000000000) return "";
    const time_t n = time(nullptr);
    struct tm a, b;
    localtime_r(&t, &a), localtime_r(&n, &b);
    if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) return clock_text(t);
    char s[32];
    strftime(s, sizeof s, a.tm_year == b.tm_year ? "%e %b" : "%b %Y", &a);
    return s[0] == ' ' ? s + 1 : s;
}

struct Files : App {
    std::string dir, note, preview_of, preview;
    std::vector<Entry> v;
    ListState st;
    std::vector<std::pair<std::string, int>> back;   // where we came from
    int sort = 0;                                     // name, newest, largest
    bool hidden = false;
    std::shared_ptr<FileJob> job;
    std::vector<int> menu_do;
    enum { OPEN, EDIT, COPY, CUT, PASTE, RENAME, DELETE, NEWDIR, NEWFILE, TERM, SORT, HIDDEN, MARK, RUN };

    void opened(const std::string &arg) override
    {
        sort = cfg::num("files.sort", 0), hidden = cfg::num("files.hidden", 0);
        vfs::Stat s;
        std::string d = arg;
        if (!d.empty() && vfs::stat(d, &s) == 0 && !s.isdir()) d = vfs::dirname(d);
        go(d.empty() || !vfs::isdir(d) ? home() : d);
    }
    std::string home() { const std::string h = os::self()->getenv("HOME"); return h.empty() ? "/" : h; }

    void read(const std::string &keep = "")
    {
        std::vector<std::string> n;
        const int e = vfs::list(dir, n);
        note = e ? std::string("This folder can't be opened: ") + os::errstr(e) : "";
        v.clear();
        for (auto &x : n) {
            if (!hidden && x[0] == '.') continue;
            Entry q;
            q.name = x;
            if (vfs::stat(vfs::join(dir, x), &q.st)) vfs::lstat(vfs::join(dir, x), &q.st);
            v.push_back(q);
        }
        std::stable_sort(v.begin(), v.end(), [&](const Entry &a, const Entry &b) {
            if (a.st.isdir() != b.st.isdir()) return a.st.isdir();
            if (sort == 1 && a.st.mtime != b.st.mtime) return a.st.mtime > b.st.mtime;
            if (sort == 2 && a.st.size != b.st.size) return a.st.size > b.st.size;
            return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
        });
        if (!keep.empty()) for (size_t i = 0; i < v.size(); i++) if (v[i].name == keep) st.sel = (int)i, st.shown = -1;
        ui.dirty = true;
    }
    void go(const std::string &d, bool remember = true)
    {
        const std::string from = dir;
        if (remember && !dir.empty()) back.push_back({dir, st.sel});
        dir = d;
        vfs::chdir(d);
        st = ListState();
        read(from.size() > d.size() ? vfs::basename(from) : "");
        title(d == home() ? "Home" : d == "/mnt/sd" ? "Card" : d == "/" ? "System" : vfs::basename(d));
    }
    void up() { if (dir != "/") go(vfs::dirname(dir), false); }
    std::string path(int i) { return vfs::join(dir, v[(size_t)i].name); }
    std::vector<std::string> picked()
    {
        std::vector<std::string> p;
        for (size_t i = 0; i < v.size(); i++) if (v[i].marked) p.push_back(path((int)i));
        if (p.empty() && st.sel < (int)v.size()) p.push_back(path(st.sel));
        return p;
    }
    static std::string many(const std::vector<std::string> &p) { return p.size() == 1 ? "\"" + vfs::basename(p[0]) + "\"" : std::to_string(p.size()) + " things"; }

    void act(int a)
    {
        const bool any = st.sel < (int)v.size();
        const auto p = picked();
        switch (a) {
            case OPEN: if (any) { if (v[(size_t)st.sel].st.isdir()) go(path(st.sel)); else open_file(path(st.sel)); } break;
            case EDIT: if (any) launch("editor", path(st.sel), true); break;
            case RUN: if (any) launch("terminal", (util::ends_with(v[(size_t)st.sel].name, ".py") ? "python " : "bash ") + util::shell_quote(path(st.sel)), true); break;
            case COPY: case CUT: if (!p.empty()) { std::lock_guard<std::mutex> lk(g_mx); g_clip = p, g_cut = a == CUT; toast(std::string(a == CUT ? "Ready to move " : "Copied ") + many(p), a == CUT ? I_CUT : I_COPY); } break;
            case PASTE: {
                std::lock_guard<std::mutex> lk(g_mx);
                if (g_clip.empty()) { toast("Nothing has been copied", I_PASTE); break; }
                job = file_job(g_cut ? FileJob::MOVE : FileJob::COPY, g_clip, dir);
                if (g_cut) g_clip.clear();
                break;
            }
            case RENAME: if (any) ui.prompt("rename", "New name", v[(size_t)st.sel].name, "Rename"); break;
            case DELETE: if (!p.empty()) ui.ask("delete", "Delete " + many(p) + "?", "There's no way to get it back.", "Delete", true); break;
            case NEWDIR: ui.prompt("newdir", "New folder", "", "Create"); break;
            case NEWFILE: ui.prompt("newfile", "New text file", "notes.txt", "Create"); break;
            case TERM: launch("terminal", "cd " + util::shell_quote(dir), true); break;
            case SORT: ui.open_menu("sort", "Sort by", {"Name", "Newest first", "Largest first"}, {I_TEXT, I_CLOCK, I_ARCHIVE}); break;
            case HIDDEN: hidden = !hidden; cfg::set("files.hidden", (int)hidden); read(); break;
            case MARK: if (any) { v[(size_t)st.sel].marked = !v[(size_t)st.sel].marked; if (st.sel + 1 < (int)v.size()) st.sel++; } break;
        }
    }
    void menu(bool on_file)
    {
        std::vector<std::string> n;
        std::vector<Icon> ic;
        menu_do.clear();
        auto add = [&](int a, const char *t, Icon i) { menu_do.push_back(a), n.push_back(t), ic.push_back(i); };
        if (on_file && st.sel < (int)v.size()) {
            const Entry &e = v[(size_t)st.sel];
            add(OPEN, "Open", I_FILE);
            if (!e.st.isdir()) { add(EDIT, "Edit", I_EDIT); if (util::ends_with(e.name, ".sh") || util::ends_with(e.name, ".py")) add(RUN, "Run", I_PLAY); }
            add(COPY, "Copy", I_COPY), add(CUT, "Move", I_CUT), add(RENAME, "Rename", I_TEXT), add(DELETE, "Delete", I_TRASH);
        } else {
            add(NEWDIR, "New folder", I_PLUS), add(NEWFILE, "New text file", I_TEXT);
            { std::lock_guard<std::mutex> lk(g_mx); if (!g_clip.empty()) add(PASTE, "Paste here", I_PASTE); }
            add(TERM, "Terminal here", I_TERMINAL), add(SORT, "Sort by", I_FILTER), add(HIDDEN, hidden ? "Hide hidden files" : "Show hidden files", I_EYE);
        }
        ui.open_menu("menu", on_file ? v[(size_t)st.sel].name : "", n, ic);
    }

    int period() override { return job ? 200 : 1500; }
    bool tick() override
    {
        if (job && job->done) {
            const std::string e = job->error();
            if (!e.empty()) toast(e, I_WARNING);
            else if (job->files) toast(std::to_string(job->files.load()) + (job->files == 1 ? " file " : " files ") + (job->kind == FileJob::DELETE ? "deleted" : job->kind == FileJob::MOVE ? "moved" : "copied"), I_CHECK);
            os::WaitResult r;
            os::wait(job->pid, &r, true);
            job = nullptr;
            read();
        }
        return job != nullptr;
    }
    bool event(Event &e) override
    {
        if (e.t == Event::COPY) { act(COPY); return true; }
        if (e.t == Event::CUT) { act(CUT); return true; }
        if (e.t == Event::PASTE && !ui.modal()) { act(PASTE); return true; }
        if (e.t == Event::USER) { vfs::Stat s; if (vfs::stat(e.s, &s) == 0) go(s.isdir() ? e.s : vfs::dirname(e.s)); return true; }
        if (e.t == Event::FOCUS) { read(st.sel < (int)v.size() ? v[(size_t)st.sel].name : ""); return true; }
        return false;
    }

    void view() override
    {
        Rect r = ui.body();
        Rect bar = r.top(32);
        ui.first("files");
        if (ui.drawing) { ui.g.fill(bar, th.panel); ui.g.hline(0, bar.b() - 1, ui.w, th.line); }
        bar.w -= 2;
        if (ui.icon_button(bar.left(36), I_UP, "up", false, dir != "/")) up();
        if (ui.icon_button(bar.right(36), I_MORE, "more")) menu(false);
        {   // where we are; a tap offers the usual places
            const Rect p = bar.in(2, 3);
            const auto h = ui.hit(ui.id("path"), p);
            if (ui.drawing) {
                ui.g.round(p, RAD, h.focus ? th.accent : h.down ? th.press : th.card);
                const std::string hm = home();
                std::string t = dir;
                if (!t.compare(0, hm.size(), hm)) t = "Home" + t.substr(hm.size());
                else if (!t.compare(0, 7, "/mnt/sd")) t = "Card" + t.substr(7);
                while (text_w(t, F12) > p.w - 16) {   // the first folders go; the last one's name is cut if it's too long by itself
                    const size_t q = t.find('/', t.compare(0, 2, "..") ? 1 : 3);
                    if (q == std::string::npos) break;
                    t = ".." + t.substr(q);
                }
                ui.g.text_in(p.in(8, 0), t, F12, h.focus ? th.on_accent : th.text);
            }
            if (h.click) ui.open_menu("places", "Go to", {"Home", "Card", "System", "Pictures"}, {I_HOME, I_CARD, I_CHIP, I_IMAGE});
        }
        if (job) {
            const Rect b = r.bottom(34);
            if (ui.drawing) {
                ui.g.fill(b, th.panel);
                static const char *const W[] = {"Copying ", "Moving ", "Deleting "};
                ui.g.text(10, b.y + 4, W[job->kind] + job->current(), F10, th.text, ui.w - 60);
                const uint64_t t = job->total ? job->total.load() : 1;
                ui.g.round({10, b.y + 22, ui.w - 60, 4}, 2, th.press);
                if (job->kind != FileJob::DELETE) ui.g.round({10, b.y + 22, (int)((uint64_t)(ui.w - 60) * job->bytes / t), 4}, 2, th.accent);
            }
            if (ui.icon_button({ui.w - 42, b.y, 40, 34}, I_CLOSE, "stop")) os::kill(job->pid, os::sig::TERM);
        }
        int held = -1;
        const int was = st.sel;
        const int hit = ui.list("files", r, (int)v.size(), 30, st, [&](int i, Rect q, bool sel) {
            const Entry &e = v[(size_t)i];
            const std::string right = ui.w < 200 ? "" : e.st.isdir() ? when(e.st.mtime) : os::human(e.st.size) + "   " + when(e.st.mtime);
            if (e.marked) ui.g.round(q.in(4, 1), RAD, th.card);
            ui.row(q, sel, e.marked ? I_CHECK : icon_of(e.name, e.st), e.name, "", right, e.marked ? th.accent : color_of(icon_of(e.name, e.st)));
        }, &held);
        if (st.sel != was) lower_dirty();
        if (hit >= 0) act(OPEN);
        if (held >= 0) menu(true);
        if (ui.drawing && v.empty()) ui.g.text_in(r, note.empty() ? "This folder is empty" : note, F12, th.dim, CENTER);
        // what Linux file managers have on these keys
        if ((!back.empty() || dir != "/") && (ui.key(K_BKSP) || ui.key(K_ESC))) { if (!back.empty()) { const auto b = back.back(); back.pop_back(); go(b.first, false); st.sel = b.second; } else up(); }
        else if (ui.key(K_DEL)) act(DELETE);
        else if (ui.key(K_F2) || ui.plain('r')) act(RENAME);
        else if (ui.key(' ')) act(MARK);
        else if (ui.key('c', M_CTRL)) act(COPY);
        else if (ui.key('x', M_CTRL)) act(CUT);
        else if (ui.key('v', M_CTRL)) act(PASTE);
        else if (ui.key('n', M_CTRL) || ui.plain('n')) act(NEWDIR);
        else if (ui.key('h', M_CTRL)) act(HIDDEN);
        else if (ui.key('t', M_CTRL)) act(TERM);
        else if (ui.key('e', M_CTRL) || ui.plain('e')) act(EDIT);
        else if (ui.plain('h')) go(home());
        else if (ui.plain('s')) go("/mnt/sd");

        int i;
        std::string t;
        if (ui.picked("menu", &i) && i < (int)menu_do.size()) act(menu_do[(size_t)i]);
        if (ui.picked("sort", &i)) { sort = i; cfg::set("files.sort", i); read(); }
        if (ui.picked("places", &i)) {
            static const char *const P[] = {"", "/mnt/sd", "/", "/mnt/sd/Pictures"};
            if (i == 1 && !c1::status().card) toast("There's no card in the microDeck", I_CARD);
            else { std::string d = i ? P[i] : home(); if (i == 3 && !vfs::isdir(d)) d = home() + "/Pictures"; if (vfs::isdir(d)) go(d); else toast("No pictures yet: Opt P takes one", I_IMAGE); }
        }
        if (ui.agreed("delete")) job = file_job(FileJob::DELETE, picked());
        if (ui.entered("rename", &t) && !t.empty() && st.sel < (int)v.size() && t != v[(size_t)st.sel].name) {
            const std::string to = vfs::join(dir, t);
            const int e = t.find('/') != std::string::npos ? -EINVAL : vfs::exists(to) ? -EEXIST : vfs::rename(path(st.sel), to);
            if (e) toast(os::errstr(e), I_WARNING);
            read(t);
        }
        if (ui.entered("newdir", &t) && !t.empty()) { const int e = vfs::mkdir(vfs::join(dir, t), 0755); if (e) toast(os::errstr(e), I_WARNING); read(t); }
        if (ui.entered("newfile", &t) && !t.empty()) {
            const std::string p = vfs::join(dir, t);
            const int e = vfs::exists(p) ? -EEXIST : vfs::write_file(p, "");
            if (e) toast(os::errstr(e), I_WARNING);
            else { read(t); launch("editor", p, true); }
        }
    }

    bool lower(Gfx &g) override
    {
        if (st.sel >= (int)v.size()) return false;
        const Entry &e = v[(size_t)st.sel];
        const std::string p = path(st.sel);
        g.fill(th.bg);
        g.icon(8, 8, icon_of(e.name, e.st), color_of(icon_of(e.name, e.st)), 32);
        g.text(48, 6, e.name, F12B, th.text, LW - 54);
        g.text(48, 24, (e.st.isdir() ? std::string("Folder") : os::human(e.st.size)) + "   " + when(e.st.mtime) + "   " + vfs::mode_string(e.st.mode), F10, th.dim, LW - 54);
        g.hline(8, 45, LW - 16, th.line);
        if (preview_of != p) {
            preview_of = p, preview.clear();
            if (e.st.isdir()) {
                std::vector<std::string> n;
                vfs::list(p, n);
                for (auto &x : n) { if (x[0] == '.' && !hidden) continue; preview += x + "\n"; if (preview.size() > 600) break; }
                if (preview.empty()) preview = "Empty";
            } else if (e.st.isreg() && e.st.size) {
                os::FileP f;
                char b[512];
                const long k = vfs::open(p, os::RD, &f) ? 0 : f->read(b, sizeof b);
                int bin = 0;
                for (long i = 0; i < k; i++) bin += (uint8_t)b[i] < 9 || b[i] == 127;
                if (bin > 2) for (long i = 0; i < k && i < 96; i++) { preview += os::format("%02x%s", (uint8_t)b[i], i % 16 == 15 ? "\n" : " "); }
                else preview.assign(b, k > 0 ? (size_t)k : 0);
            }
        }
        const TermFont &f = mono_font(1);
        int y = 50;
        for (auto &l : util::split(preview, '\n')) {
            if (y + f.h > LH - 2) break;
            std::string s;
            for (char c : l) s += c == '\t' ? "  " : std::string(1, c);
            g.mono(8, y, s.substr(0, 56), f, th.dim);
            y += f.h + 1;
        }
        return true;
    }
};
}  // namespace
TANDEM_APP(files, "Files", I_FILES, 0x3E9BFF, Files, 14, 2, true, "Folders and files, here and on the card")
