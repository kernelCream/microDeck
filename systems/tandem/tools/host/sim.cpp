// microDeck on a PC. With no arguments: a window with both screens; the mouse is the finger and the keyboard is Core 1's
// (Ctrl, Alt and Shift as they are, Super or Menu is Opt, the right Ctrl is Fn, F12 is G0; real arrows work too).
//   sim script.txt    plays a script and writes pictures (tools/host/scripts)
//     k t | k ctrl+c | k opt+tab | k fn+up     tap keys            type some text
//     hold opt / let opt                       a key held down     tap x y | press x y | drag x y x y [ms]
//     set key value                            a setting
//     robot [speed] | me                       who drives in Rally, and how fast time goes there
//     wait ms | shot name | tour | run shell command | loss 0.001 | cut | join
#include "wm.h"
#include "host.h"
#include "init.h"
#include "os.h"
#include "port.h"
#include "core1.h"
#include "rally_bot.h"
#include "microai/ask.h"
#define Font X11Font   // names X11 takes that are ours too
#define KeyCode X11KeyCode
#include <signal.h>
#include <X11/Xlib.h>
#include <X11/Xutil.h>
#include <X11/keysym.h>
#undef Font
#undef KeyCode
#include <fstream>
#include <iostream>
#include <math.h>
#include <sstream>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

static void both(std::vector<uint16_t> &o)   // as they sit on the deck: 320 x 387
{
    o.assign(320 * 387, 0x18C3);
    memcpy(o.data(), host::shown, sizeof host::shown);
    for (int y = 0; y < 135; y++) memcpy(&o[(252 + y) * 320 + 40], host::lower() + y * 240, 480);
}

static int raw_of(const std::string &n)
{
    static const std::pair<const char *, int> N[] = {{"fn", 28}, {"shift", 29}, {"ctrl", 42}, {"opt", 43}, {"alt", 44}, {"tab", 14}, {"enter", 41}, {"bksp", 13}, {"space", 55}, {"esc", 0}, {"g0", 60},
                                                     {"up", 39}, {"down", 53}, {"left", 52}, {"right", 54}};
    for (auto &k : N) if (n == k.first) return k.second;
    return n.size() == 1 ? key_raw(n[0]) : -1;
}
static void down(int r) { host::key(r, true); usleep(14000); }
static void up(int r) { host::key(r, false); usleep(14000); }
static void combo(const std::string &s)
{
    std::vector<int> ks;
    size_t i = 0;
    while (i < s.size()) {
        size_t e = s.find('+', i + 1);
        if (e == std::string::npos) e = s.size();
        ks.push_back(raw_of(s.substr(i, e - i)));
        i = e + 1;
    }
    for (int k : ks) if (k >= 0) down(k); else std::cerr << "no key: " << s << "\n";
    for (size_t j = ks.size(); j-- > 0;) up(ks[j]);
}

static int script(const char *file)
{
    std::ifstream f(file);
    std::string l;
    mkdir("out", 0755);
    std::vector<uint16_t> px;
    while (std::getline(f, l)) {
        std::istringstream s(l);
        std::string c, a;
        s >> c;
        if (c.empty() || c[0] == '#') continue;
        if (c == "k") { while (s >> a) combo(a); usleep(60000); }
        else if (c == "type") {
            std::getline(s, a);
            for (char ch : a.substr(a.empty() ? 0 : 1)) {
                const int r = key_raw(ch);
                if (r < 0) continue;
                if (key_shifted(ch)) down(29);
                down(r), up(r);
                if (key_shifted(ch)) up(29);
            }
            usleep(60000);
        } else if (c == "hold") { s >> a; down(raw_of(a)); }
        else if (c == "let") { s >> a; up(raw_of(a)); }
        else if (c == "tap" || c == "press") { int x, y; s >> x >> y; wm::input_touch(true, x, y); usleep(c == "tap" ? 60000 : 700000); wm::input_touch(false, x, y); usleep(120000); }
        else if (c == "drag") {
            int x, y, u, v, ms = 250;
            s >> x >> y >> u >> v >> ms;
            const int n = ms / 16 + 1;
            for (int i = 0; i <= n; i++) { wm::input_touch(true, x + (u - x) * i / n, y + (v - y) * i / n); usleep(16000); }
            wm::input_touch(false, u, v);
            usleep(80000);
        } else if (c == "pinch") {   // pinch x y from to [ms]: two fingers either side of a place, so far apart
            int x, y, a, b, ms = 300;
            s >> x >> y >> a >> b >> ms;
            const int n = ms / 16 + 1;
            for (int i = 0; i <= n; i++) { const int d = a + (b - a) * i / n; wm::input_touch(true, x - d / 2, y, x + d / 2, y); usleep(16000); }
            wm::input_touch(false, x - b / 2, y);
            usleep(80000);
        } else if (c == "wait") { int ms; s >> ms; usleep((useconds_t)ms * 1000); }
        else if (c == "shot") { s >> a; usleep(150000); both(px); if (!host::png("out/" + a + ".png", px.data(), 320, 387, 2)) std::cerr << "can't write " << a << "\n"; }
        else if (c == "tour") wm::open_tour();
        else if (c == "robot") { float h = 1; s >> h; rally::g_trial = {rally::robot, h}; }
        else if (c == "set") { std::string v; s >> a >> std::ws; std::getline(s, v); cfg::set(a.c_str(), v); }
        else if (c == "me") rally::g_trial = {};
        else if (c == "open") { s >> a; std::string r; std::getline(s, r); wm::launch(a, r.empty() ? "" : r.substr(1), true); usleep(300000); }
        else if (c == "lay") { int x, y, z; s >> x >> y >> z; host::lay(x, y, z); }
        else if (c == "cut") host::cut_wire(true);
        else if (c == "join") host::cut_wire(false);
        else std::cerr << "script: what's " << c << "?\n";
    }
    return 0;
}

static int window()
{
    Display *d = XOpenDisplay(nullptr);
    if (!d) { std::cerr << "no X display; give me a script\n"; return 1; }
    const int K = 2, W = 320 * K, H = 387 * K, sc = DefaultScreen(d);
    Window w = XCreateSimpleWindow(d, RootWindow(d, sc), 0, 0, W, H, 0, 0, 0x1A1D21);
    XStoreName(d, w, "microDeck: Tandem");
    XSelectInput(d, w, KeyPressMask | KeyReleaseMask | ButtonPressMask | ButtonReleaseMask | PointerMotionMask | FocusChangeMask | StructureNotifyMask);
    Atom del = XInternAtom(d, "WM_DELETE_WINDOW", False);
    XSetWMProtocols(d, w, &del, 1);
    XSizeHints hints = {};
    hints.flags = PMinSize | PMaxSize, hints.min_width = hints.max_width = W, hints.min_height = hints.max_height = H;
    XSetWMNormalHints(d, w, &hints);
    XMapWindow(d, w);
    std::vector<uint32_t> img((size_t)W * H);
    XImage *xi = XCreateImage(d, DefaultVisual(d, sc), 24, ZPixmap, 0, (char *)img.data(), W, H, 32, 0);
    GC gc = XCreateGC(d, w, 0, nullptr);
    std::vector<uint16_t> px, was;
    bool finger = false;
    for (;;) {
        while (XPending(d)) {
            XEvent e;
            XNextEvent(d, &e);
            if (e.type == ClientMessage) return 0;
            if (e.type == ButtonPress || e.type == ButtonRelease || e.type == MotionNotify) {
                const int x = std::min(319, std::max(0, e.xmotion.x / K)), y = std::min(239, std::max(0, e.xmotion.y / K));
                if (e.type == ButtonPress && e.xbutton.button == 1 && e.xbutton.y / K < 240) finger = true, wm::input_touch(true, x, y);
                else if (e.type == ButtonRelease && finger) finger = false, wm::input_touch(false, x, y);
                else if (e.type == MotionNotify && finger) wm::input_touch(true, x, y);
            }
            if (e.type == KeyPress || e.type == KeyRelease) {
                if (e.type == KeyRelease && XPending(d)) {   // the PC's own key repeat
                    XEvent n;
                    XPeekEvent(d, &n);
                    if (n.type == KeyPress && n.xkey.time == e.xkey.time && n.xkey.keycode == e.xkey.keycode) { XNextEvent(d, &n); continue; }
                }
                const KeySym ks = XLookupKeysym(&e.xkey, 0);
                const bool dn = e.type == KeyPress;
                int r = -1, fn = 0;
                switch (ks) {
                    case XK_Control_L: r = 42; break;
                    case XK_Shift_L: case XK_Shift_R: r = 29; break;
                    case XK_Alt_L: r = 44; break;
                    case XK_Super_L: case XK_Super_R: case XK_Menu: case XK_Alt_R: case XK_ISO_Level3_Shift: r = 43; break;
                    case XK_Control_R: r = 28; break;
                    case XK_Return: r = 41; break;
                    case XK_BackSpace: r = 13; break;
                    case XK_Tab: r = 14; break;
                    case XK_F12: r = 60; break;
                    case XK_Escape: r = 0, fn = 1; break;
                    case XK_Up: r = 39, fn = 1; break;
                    case XK_Down: r = 53, fn = 1; break;
                    case XK_Left: r = 52, fn = 1; break;
                    case XK_Right: r = 54, fn = 1; break;
                    default: if (ks < 0x80) r = key_raw((char)ks);
                }
                if (fn && dn) host::key(28, true), usleep(12000);
                if (r >= 0) host::key(r, dn);
                if (fn && !dn) usleep(12000), host::key(28, false);
            }
        }
        both(px);
        if (px != was) {
            was = px;
            for (int y = 0; y < H; y++)
                for (int x = 0; x < W; x++) {
                    const uint16_t c = px[(size_t)(y / K * 320 + x / K)];
                    img[(size_t)(y * W + x)] = (uint32_t)((c >> 11) * 255 / 31) << 16 | (uint32_t)((c >> 5 & 63) * 255 / 63) << 8 | (uint32_t)((c & 31) * 255 / 31);
                }
            XPutImage(d, w, gc, xi, 0, 0, 0, 0, (unsigned)W, (unsigned)H);
            XFlush(d);
        }
        usleep(12000);
    }
}

int main(int argc, char **argv)
{
    if (const char *g = getenv("GEMINI")) ai::g_base = g;   // a pretend one (gemini_fake.py)
    signal(SIGPIPE, SIG_IGN);   // lwIP has no such thing: a closed socket is just an error there
    const char *loss = getenv("LOSS");
    os::kernel_init();
    host::core1_start(loss ? atof(loss) : 0);
    wm::g_first_tour = argc < 2 || getenv("TOUR");   // a script asks for it: open tour
    init::boot_desktop(wm::start);
    if (argc > 1) usleep(700000);
    const int r = argc > 1 ? script(argv[1]) : window();
    fflush(stdout);
    _exit(r);
}
