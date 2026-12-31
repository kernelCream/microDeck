// Windows and the processes behind them. The shell is in shell.cpp.
#include "wm_int.h"
#include "os.h"
#include "port.h"
#include "util.h"
#include "vfs.h"
#include "users.h"
#include <string.h>
#include <algorithm>

namespace wm {

std::recursive_mutex g_wins;
std::vector<Window *> g_z;
static int s_next = 1;

// ---------------------------------------------------------------- the apps
static AppInfo *s_apps;
static int app_cmd(int argc, char **argv);
AppReg::AppReg(AppInfo *a)
{
    a->next = s_apps; s_apps = a;
    static os::Cmd c[16];   // each app is a command as well
    static size_t n;
    if (n < sizeof c / sizeof *c) { c[n] = {a->id, app_cmd, 8, a->about, nullptr}; os::CmdReg r(&c[n++]); }
}
const AppInfo *first_app() { return s_apps; }
const AppInfo *find_app(const std::string &n)
{
    for (const AppInfo *a = s_apps; a; a = a->next) if (!strcasecmp(a->id, n.c_str()) || !strcasecmp(a->name, n.c_str())) return a;
    return nullptr;
}
std::vector<const AppInfo *> apps()
{
    std::vector<const AppInfo *> v;
    for (const AppInfo *a = s_apps; a; a = a->next) v.push_back(a);
    std::sort(v.begin(), v.end(), [](const AppInfo *a, const AppInfo *b) { return a->order < b->order; });
    return v;
}

// ---------------------------------------------------------------- windows
Window::~Window() { disp::let_go(front), disp::let_go(back); port::big_free(front); port::big_free(back); port::big_free(low_front); port::big_free(low_back); }

void post(Window *w, const Event &e)
{
    if (w && e.t == Event::CLOSE) os::kill(w->pid, os::sig::CONT);   // a program that's paused wouldn't hear it
    std::lock_guard<std::mutex> lk(w->mx);
    if (e.t == Event::NONE && !w->q.empty()) return;
    if (e.t == Event::MOVE && !w->q.empty() && w->q.back().t == Event::MOVE) w->q.back() = e;   // only where the finger is now
    else if (w->q.size() < 64) w->q.push_back(e);
    w->cv.notify_all();
}

static bool next_event(Window *w, Event *e, int wait)
{
    std::unique_lock<std::mutex> lk(w->mx);
    if (w->q.empty() && wait > 0) w->cv.wait_for(lk, std::chrono::milliseconds(wait > 100 ? 100 : wait));
    if (w->q.empty()) return false;
    *e = w->q.front();
    w->q.pop_front();
    return true;
}

static Window *make_window(const AppInfo *a, App *app)
{
    auto *w = new Window;
    w->pid = os::self()->pid;
    w->info = a, w->app = app, w->title = a->name;
    w->uid = os::self()->uid;
    std::lock_guard<std::recursive_mutex> lk(g_wins);
    w->id = s_next++;
    place(w, Window::MAX);
    g_z.push_back(w);
    slide_in(w);
    appeared();
    focus_changed();
    return w;
}

static void drop_window(Window *w)
{
    {
        std::lock_guard<std::recursive_mutex> lk(g_wins);
        g_z.erase(std::remove(g_z.begin(), g_z.end(), w), g_z.end());
        forget(w);
        focus_changed();
    }
    delete w;
}

bool App::focused() const { std::lock_guard<std::recursive_mutex> lk(g_wins); return top_window() == win; }
void App::poke() { post(win, Event()); }
void App::title(const std::string &t)
{
    std::lock_guard<std::recursive_mutex> lk(g_wins);
    if (win->title == t) return;
    win->title = t;
    refresh();
}

void App::pass(const Event &e)
{
    ui.begin(&e, win->back, win->bw, win->bh, os::millis());
    view();
    ui.overlay();
    ui.end();
    if (ui.answered()) {   // a menu or question was answered: the window hears it before it's drawn
        Event none;
        ui.begin(&none, win->back, win->bw, win->bh, os::millis());
        view();
        ui.overlay();
        ui.end();
    } else if (ui.outermost()) go_home();   // Del at an app's first page
}

int App::run(const std::string &arg)
{
    win = make_window(info, this);
    os::self()->gui = true;
    auto fit = [&] {
        Rect r;
        { std::lock_guard<std::recursive_mutex> lk(g_wins); r = win->r; }
        if (r.w == win->bw && r.h == win->bh && win->back) return;
        Color *n = (Color *)port::big_alloc((size_t)r.w * r.h * 2);
        if (!n && win->back) return;   // no room: it stays the size it was
        std::lock_guard<std::mutex> lk(win->mx);
        disp::let_go(win->back);
        port::big_free(win->back);
        win->back = n, win->bw = r.w, win->bh = r.h;
    };
    fit();
    ui.w = win->bw, ui.h = win->bh;
    if (!win->back) { drop_window(win); return 1; }
    opened(arg);
    uint32_t next_tick = os::millis() + (uint32_t)period();
    while (!quit_) {
        if (os::check()) break;   // killed
        uint32_t now = os::millis();
        int wait = ui.dirty ? 0 : (int32_t)(next_tick - now);
        if (ui.anim && wait > 16) wait = 16;
        if (low_ && lower_every && focused()) wait = std::min(wait, std::max(0, (int)(low_at_ + (uint32_t)lower_every - now)));   // the last of it isn't left waiting
        Event e;
        bool got = next_event(win, &e, wait);
        now = os::millis();
        if ((int32_t)(now - next_tick) >= 0) {
            if (tick()) ui.dirty = true;
            next_tick = now + (uint32_t)period();
        }
        if (!got && ui.anim) { e = Event(); e.t = Event::TICK; got = true; }
        for (int k = 0; got && k < 24 && !quit_; k++) {
            if (e.t == Event::PAGE) turn_page(), ui.dirty = true;
            else if (event(e)) ui.dirty = true;
            else switch (e.t) {
                case Event::CLOSE: if (close()) quit(); else ui.dirty = true; break;
                case Event::RESIZE: fit(); ui.dirty = true; break;
                case Event::FOCUS: case Event::BLUR: ui.dirty = low_ = true; break;
                case Event::USER: case Event::NONE: ui.dirty = true; break;
                default:
                    fit();
                    pass(e);
                    if (e.t != Event::MOVE || ui.anim) ui.dirty = true;
            }
            got = next_event(win, &e, 0);
        }
        if (quit_) break;
        if (ui.dirty) {
            ui.dirty = false;
            low_ = true;
            fit();
            disp::let_go(win->back);   // the one before may still be on its way to the panel
            ui.begin(nullptr, win->back, win->bw, win->bh, os::millis());
            if (!covers) ui.g.fill(th.bg);
            view();
            ui.overlay();
            ui.end();
            {
                std::lock_guard<std::mutex> lk(win->mx);
                std::swap(win->front, win->back);
                std::swap(win->fw, win->bw), std::swap(win->fh, win->bh);
                win->fresh = true;
                win->typing = ui.typing, win->terminal = terminal;
            }
            if (!win->back) {   // the first frame: a second surface
                win->back = (Color *)port::big_alloc((size_t)win->fw * win->fh * 2);
                win->bw = win->fw, win->bh = win->fh;
                if (!win->back) break;
            }
            shown(win, true, false);
        }
        if (low_ && focused() && (!lower_every || os::millis() - low_at_ >= (uint32_t)lower_every)) {
            low_ = false, low_at_ = os::millis();
            if (!win->low_back) win->low_back = (Color *)port::big_alloc(LW * LH * 2);
            Gfx lg(win->low_back, LW, LH);
            const bool own = win->low_back && lower(lg);   // no memory for it: the keys are listed instead
            auto h = own ? std::vector<Hint>() : hints();
            std::lock_guard<std::mutex> lk(win->mx);
            win->has_low = own, win->page = has_page();
            win->hints = std::move(h);
            if (own) std::swap(win->low_front, win->low_back);
            win->low_fresh = true;
            shown(win, false, true);
        }
    }
    drop_window(win);
    return 0;
}

int launch(const std::string &id, const std::string &arg, bool another)
{
    const AppInfo *a = find_app(id);
    if (!a) return -ENOENT;
    if (!another && (!a->many || arg.empty())) {   // one that's open comes up: another only when it's asked for
        std::lock_guard<std::recursive_mutex> lk(g_wins);
        for (size_t i = g_z.size(); i--;)
            if (Window *w = g_z[i]; w->info == a) {
                const int pid = w->pid;
                if (!arg.empty()) { Event e; e.t = Event::USER; e.s = arg; post(w, e); }
                appeared();
                raise(w);
                return pid;
            }
    }
    if (port::mem_free() < 1100 * 1024) { toast("Not enough memory: close a window first", I_WARNING); return -ENOMEM; }
    const std::string as = arg;
    users::User u;
    const bool known = users::by_name(users::DEFAULT_USER, &u);
    return os::spawn(a->id, arg.empty() ? a->id : std::string(a->id) + " " + arg, (size_t)a->stack_kb * 1024, 0, [a, as]() {
        App *app = a->make();
        app->info = a;
        const int r = app->run(as);
        delete app;
        return r;
    }, [&](os::Proc *p) {
        // a window belongs to whoever is logged in on the desktop, not to who asked for it with sudo
        if (known) { users::become(p, u, true); if (p->cwd == "/" || !vfs::isdir(p->cwd)) p->cwd = u.home; }
        p->ppid = 1;
        p->sid = p->pid;
        p->ctty = nullptr;
        p->sigignore = 0;   // the desktop ignores every signal; what it starts mustn't (kill, Ctrl+C in a terminal)
        for (auto &f : p->fd) f = nullptr;
    });
}

bool open_file(const std::string &path)
{
    vfs::Stat st;
    if (vfs::stat(path, &st)) return false;
    if (st.isdir()) return launch("files", path, true) > 0;
    std::string e = path.substr(path.rfind('.') == std::string::npos ? path.size() : path.rfind('.') + 1);
    for (auto &c : e) c = (char)tolower(c);
    if (e == "pcap" || e == "cap") return launch("packets", path) > 0;
    if (e == "tdg") return launch("groove", path) > 0;
    if (e == "wav") return launch("terminal", "play " + util::shell_quote(path), true) > 0;
    if (e == "sh") return launch("terminal", "bash " + util::shell_quote(path), true) > 0;
    return launch("editor", path, true) > 0;
}

// ---------------------------------------------------------------- from the command line
// Windows open for whoever the desktop belongs to, as that user: nobody else (but root) may ask for one.
static bool may(const char *cmd)
{
    users::User u;
    const int me = os::self()->euid;
    if (!me || (users::by_name(users::DEFAULT_USER, &u) && u.uid == me)) return true;
    os::eprintf("%s: cannot open display: Permission denied\n", cmd);
    return false;
}
static int app_cmd(int argc, char **argv)   // files [folder], editor [file], settings [page], terminal [command...]
{
    const std::string id = argv[0];
    const char *takes = id == "terminal" ? " [command...]" : id == "settings" ? " [page]" : id == "microai" ? " [question]" : id == "files" ? " [folder]" : id == "editor" || id == "packets" || id == "groove" ? " [file]" : "";
    int from = 1;
    if (id == "terminal" && argc > 1 && !strcmp(argv[1], "-e")) from = 2;
    else if (argc > 1 && argv[1][0] == '-') {
        const bool help = !strcmp(argv[1], "--help");
        (help ? os::printf : os::eprintf)("Usage: %s%s\n%s\n", argv[0], takes, help ? find_app(id)->about : "It has no options.");
        return !help;
    }
    if (!may(argv[0])) return 1;
    std::string arg;
    for (int i = from; i < argc; i++) arg += (i > from ? " " : "") + std::string(argv[i]);
    if (argc > 1 && *takes && id != "terminal" && id != "settings" && id != "microai") arg = vfs::abspath(arg);
    const int r = launch(id, arg, find_app(id)->many);
    if (r < 0) os::eprintf("%s: %s\n", argv[0], strerror(-r));
    return r < 0;
}
static int open_cmd(int argc, char **argv)
{
    if (argc < 2) { os::eprintf("usage: %s file...\n", argv[0]); return 1; }
    if (!may(argv[0])) return 1;
    for (int i = 1; i < argc; i++) {
        vfs::Stat st;
        const std::string p = vfs::abspath(argv[i]);
        if (vfs::stat(p, &st)) { os::eprintf("%s: file '%s' does not exist\n", argv[0], argv[i]); return 2; }
        if (!open_file(p)) return 4;
    }
    return 0;
}
static int notify_cmd(int argc, char **argv)
{
    if (argc < 2) { os::eprintf("usage: notify-send title [text]\n"); return 1; }
    if (!may(argv[0])) return 1;
    notify(argv[1], argc > 2 ? argv[2] : "");
    return 0;
}
static int tour_cmd(int argc, char **argv)
{
    if (!may(argv[0])) return 1;
    open_tour();
    return 0;
}
DCMD_ALIAS(tour, "tour", tour_cmd, 8, "how the deck works, step by step")
DCMD_ALIAS(xdgopen, "xdg-open", open_cmd, 8, "open a file or folder in the app for it")
DCMD_ALIAS(openf, "open", open_cmd, 8, "open a file or folder in the app for it")
DCMD_ALIAS(notifysend, "notify-send", notify_cmd, 8, "show a notification on the desktop")

std::vector<WinInfo> windows()
{
    std::lock_guard<std::recursive_mutex> lk(g_wins);
    std::vector<WinInfo> v;
    static const char *const ST[] = {"full", "float", "left", "right", "top", "bottom"};
    for (auto *w : g_z) v.push_back({w->id, w->pid, w->title, w->info->id, w->hidden ? "hidden" : ST[w->state], w->r, w == top_window()});
    return v;
}
static Window *by_id(int id) { for (auto *w : g_z) if (w->id == id) return w; return nullptr; }
bool focus_window(int id)
{
    std::lock_guard<std::recursive_mutex> lk(g_wins);
    Window *w = by_id(id);
    if (w) raise(w);
    return w;
}
bool close_window(int id)
{
    std::lock_guard<std::recursive_mutex> lk(g_wins);
    Window *w = by_id(id);
    if (!w) return false;
    Event e;
    e.t = Event::CLOSE;
    post(w, e);
    return true;
}

// ---------------------------------------------------------------- the clipboard
static std::mutex s_clip_mx;
static std::string s_clip;
void clip_set(const std::string &s) { std::lock_guard<std::mutex> lk(s_clip_mx); s_clip = s.substr(0, 256 * 1024); }
std::string clip_get() { std::lock_guard<std::mutex> lk(s_clip_mx); return s_clip; }

}  // namespace wm

// ---------------------------------------------------------------- settings
#include <map>
namespace cfg {
static std::mutex s_mx;
static std::map<std::string, std::string> s_v;
static bool s_dirty;
static uint32_t s_at;
static std::string file() { return std::string("/home/") + users::DEFAULT_USER + "/.config/tandem.conf"; }

std::string get(const char *k, const char *def)
{
    std::lock_guard<std::mutex> lk(s_mx);
    auto it = s_v.find(k);
    return it == s_v.end() ? def : it->second;
}
int num(const char *k, int def)
{
    const std::string s = get(k, "");
    return s.empty() ? def : atoi(s.c_str());
}
void set(const char *k, const std::string &v)
{
    std::lock_guard<std::mutex> lk(s_mx);
    auto &x = s_v[k];
    if (x == v) return;
    x = v;
    s_dirty = true;
    s_at = os::millis();
}
void set(const char *k, int v) { set(k, std::to_string(v)); }
void load()
{
    std::string d;
    users::AsRoot r;
    if (vfs::read_file(file(), &d)) return;
    std::lock_guard<std::mutex> lk(s_mx);
    size_t i = 0;
    while (i < d.size()) {
        size_t e = d.find('\n', i);
        if (e == std::string::npos) e = d.size();
        const std::string l = d.substr(i, e - i);
        const size_t q = l.find('=');
        auto trim = [](std::string s) { while (!s.empty() && s.back() == ' ') s.pop_back(); while (!s.empty() && s[0] == ' ') s.erase(0, 1); return s; };
        if (!l.empty() && l[0] != '#' && q != std::string::npos) s_v[trim(l.substr(0, q))] = trim(l.substr(q + 1));
        i = e + 1;
    }
}
void flush()
{
    std::string o = "# Tandem's settings. Changed by the Settings app; edit it while the desktop isn't running.\n";
    {
        std::lock_guard<std::mutex> lk(s_mx);
        if (!s_dirty) return;
        s_dirty = false;
        for (auto &kv : s_v) o += kv.first + " = " + kv.second + "\n";
    }
    users::AsRoot r;
    const std::string dir = vfs::dirname(file());
    if (!vfs::exists(dir)) { vfs::mkdir(dir, 0755); vfs::chown(dir, 1000, 1000); }
    if (vfs::write_file(file(), o) == 0) vfs::chown(file(), 1000, 1000);
}
bool due() { std::lock_guard<std::mutex> lk(s_mx); return s_dirty && os::millis() - s_at > 1500; }
}
