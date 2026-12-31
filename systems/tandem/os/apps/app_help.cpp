// Help: the keyboard drawn as it is, with what each held key does, and a few pages about the rest.
#include "wm.h"
#include "os.h"
#include <string.h>

using namespace wm;

namespace {
struct Topic { const char *id, *name; Icon icon; uint32_t color; const char *text; };
const Topic TOPICS[] = {
    {"start", "Getting around", I_HOME, 0x4F9BFF,
     "Tap Opt for all the apps, then type a few letters of the one you want. The first button in the dock does the same, and so does pulling down from the top left.\n\n"
     "Esc goes home. Your apps stay open. While you're typing, hold it until the bar is full. A swipe up from the bottom edge goes home too.\n\n"
     "Alt Enter goes to the app you used before; hold Alt and press Enter again for the next. Alt Del closes the one you're in, or, among the open apps, the one you're on.\n\n"
     "The home screen has six apps in its dock. Settings, Look is where you choose them. The arrows go round it, and held they keep going.\n\n"
     "In lists the arrows are the keys marked with them: ; , . and /. Enter opens, Del goes back, and from an app's first page it goes home. While you're typing, hold Fn for the arrows.\n\n"
     "Everything works with a finger too: tap, hold for more, drag to scroll, swipe right to go back. Pull down from the top right for quick settings.\n\n"
     "After half a minute Core 2 shows a clock and what's come in, and Core 1's screen goes dark. Any key or a touch brings them back."},
    {"windows", "Windows", I_MAX, 0xFF5FA2,
     "A window fills the screen. Opt with the left or right arrow puts it on one half, so two fit side by side. Opt and down makes it float: drag it by its title. Opt and up fills the screen again.\n\n"
     "Alt Del closes it. Opt 1 to 9 picks a window by number, and a tap on its name at the top shows them all."},
    {"files", "Files and the card", I_FILES, 0xFFB02E,
     "Your own folder is Home. The card is at /mnt/sd. The rest of the system can be looked at from System, as on any Linux.\n\n"
     "Hold a file, or press M, for everything that can be done with it. Space marks several. Ctrl C, X and V copy, cut and paste them, in every window but the terminal.\n\n"
     "Eject the card in Settings, Storage before you pull it out."},
    {"terminal", "The terminal", I_TERMINAL, 0x3E4A60,
     "It's bash, with about 200 of the usual commands: ls, grep, awk, vi, nano, curl, nmap, and more. An app's name opens it, and so does open with a file. man and a name explains each one.\n\n"
     "sudo runs a command as root. Ctrl C stops what's running, Tab completes names, Fn with ; goes back through what you typed.\n\n"
     "Drag to scroll, hold a finger on a word to copy it. Opt C copies and Opt V pastes, for here Ctrl C stops things. Ctrl with - and = changes the size of the text.\n\n"
     "Apps can be opened from it: try open notes.txt, or gps &."},
    {"microai", "MicroAI", I_SPARK, 0xF0567A,
     "Type a question and press Enter. The answer comes as it's written; Enter stops it. Shift Enter begins a new line.\n\n"
     "With nothing written, the arrows and Space move through the answer. While you write, hold Fn for the arrows.\n\n"
     "Ctrl N begins a new chat, Ctrl O shows them all, Ctrl R asks again, Ctrl C copies the last answer. Hold a finger on a question to change it, on an answer to copy it.\n\n"
     "It needs Wi-Fi and a key from Google, free at aistudio.google.com/apikey. It asks Gemini 3.8 Flash first; when that's busy or used up for the day, the next one answers.\n\n"
     "Your questions go to Google, so leave out what's private. An answer can be wrong: check what matters."},
    {"editor", "Editor and scripts", I_EDITOR, 0xFFB02E,
     "Ctrl R saves a Python or shell script and runs it in the terminal under the text. While it runs, the keys are for the script; Ctrl C stops it. Then they're for the text again. After an error the cursor is at its line, with what it means.\n\n"
     "Alt 2 opens the terminal and types there, Alt 2 again puts it away, Alt 1 goes back to the text. Or tap where you want to type. Pull the bar between them to make room.\n\n"
     "Opt B puts the terminal on the bottom screen, in place of the keys, and the text has the top screen to itself. Alt 2 types in it, Alt 1 goes back. Opt B again brings the keys back.\n\n"
     "Tab completes a name. When several fit they're shown: Tab goes through them, or tap one.\n\n"
     "Ctrl space begins choosing text, Ctrl F finds, Ctrl L goes to a line, Ctrl with - and = changes the size of the text. Hold Fn for the arrows."},
    {"python", "Python", I_BOLT, 0x3B82D6,
     "learn in the terminal is a course from the first print() on, with exercises. The Editor writes scripts and runs them with Ctrl R.\n\n"
     "In the terminal, python and a file's name runs a script. python alone waits for lines: type one, Enter runs it, exit() leaves.\n\n"
     "Most scripts written for Python 3 run as they are, with files, programs, the network, JSON and the rest. help(\"modules\") lists what there is. Your own modules go beside the script or in a folder called python in Home.\n\n"
     "import deck is this microDeck: deck.beep(), deck.battery(), deck.tilt(), deck.wifi() and more. from snakebyte import * brings SnakeByte's toolbox: scr draws, scr.show() shows it.\n\n"
     "There's no pip, a script can use up to 3 MB of memory, and threads run one after another. man python has the details."},
    {"ssh", "Other computers", I_LINK, 0x2FA36B,
     "ssh name@laptop.local in the terminal gives you the command line of a Linux, Mac or Windows computer. name is your account there; its address works too, as in ssh name@192.168.1.20. exit leaves.\n\n"
     "That computer needs its SSH server switched on. Ubuntu: sudo apt install openssh-server. Windows: Settings, System, Optional features, add OpenSSH Server, then start its service.\n\n"
     "The first time it shows the computer's fingerprint and asks. ssh-copy-id name@laptop.local puts your key there, and from then on it needs no password.\n\n"
     "scp copies files: scp notes.txt name@laptop.local: sends one, scp name@laptop.local:a.txt . brings one. sftp looks round first. man ssh has the details."},
    {"network", "Networks", I_SCAN, 0x19C2B4,
     "Join Wi-Fi once in Settings and every app and command is online, now and after every start.\n\n"
     "Network finds the devices around you and the ports they answer on. nmap does the same in the terminal.\n\n"
     "Packets shows this microDeck's own traffic, or, with Core 1's radio, the Wi-Fi frames in the air. Captures are pcap files, which Wireshark opens.\n\n"
     "They only look and listen. Use them on networks that are yours, or that you've been asked to look at."},
    {"cores", "Two cores", I_CHIP, 0x9B7BFF,
     "Core 2, at the top, is the computer: it runs every program and holds the Wi-Fi. Core 1, below, looks after the keys, the card, the sound, the GPS plug and the battery.\n\n"
     "They talk over a 5 megabit cable. Monitor, Network shows how it's doing, and X-Ray shows all of it at work."},
    {"xray", "X-Ray", I_XRAY, 0x3CC4F0,
     "Six ways to look inside while it runs. Everything in them is measured, on this microDeck, now. Alt 1 to 6 or a tap on a name turns the page, Opt B puts the keys on the bottom screen.\n\n"
     "Inside is the deck in glass: drag or tilt to turn it, tap a part, tap it again to go closer, Space puts it together. Press keys and see them light up.\n\n"
     "Link shows the frames passing between the two cores, through the gap between the screens. Fill the wire to see what it carries. Spoil a frame and watch it be thrown away and sent again.\n\n"
     "Threads circle the processor they run on, the busy ones closer and faster. Those that may use either fly round both.\n\n"
     "Memory is what's in it, shown as pixels. Find a picture looks for the next window, icon or wallpaper lying about in there.\n\n"
     "Air is the Wi-Fi around you as hills over the channels, with a click for each frame. It only listens.\n\n"
     "Fractal is one picture made by three processors on two chips. Race shows how much faster they are together, Dive goes in by itself."},
};
const int TOPIC_N = sizeof TOPICS / sizeof *TOPICS;

struct Help : App {
    int tab = 0, layer = 0, open = -1;
    ListState st, sc;

    void opened(const std::string &arg) override { if (arg == "keys" || arg.empty()) tab = 0; else topic(arg); }
    bool event(Event &e) override { if (e.t == Event::USER) { if (e.s == "keys") tab = 0, open = -1; else topic(e.s); return true; } return false; }
    void topic(const std::string &a) { for (int i = 0; i < TOPIC_N; i++) if (a == TOPICS[i].id) tab = 1, open = i; }

    // what a key does with the modifier held; the short word goes on it
    static const char *on(int layer, int raw)
    {
        const std::string k = key_label(raw);
        struct W { const char *k, *t; };
        static const W FN[] = {{"Esc", "Esc"}, {"1", "F1"}, {"2", "F2"}, {"3", "F3"}, {"4", "F4"}, {"5", "F5"}, {"6", "F6"}, {"7", "F7"}, {"8", "F8"}, {"9", "F9"}, {"0", "F10"}, {"Del", "Del>"}, {"[", "PgUp"}, {"]", "PgDn"}, {";", "Up"}, {",", "Left"}, {".", "Down"}, {"/", "Right"}, {"L", "Home"}, {"'", "End"}};
        static const W CT[] = {{"C", "Copy"}, {"X", "Cut"}, {"V", "Paste"}, {"S", "Save"}, {"Z", "Undo"}, {"Y", "Redo"}, {"F", "Find"}, {"G", "Next"}, {"A", "All"}, {"N", "New"}, {"L", "Line"}, {"O", "Open"}, {"R", "Run"}, {"-", "Small"}, {"=", "Big"}, {"Space", "Mark"}};
        static const W OP[] = {{"T", "Term"}, {"F", "Files"}, {"S", "Sets"}, {"M", "Monit"}, {"E", "Edit"}, {"H", "Help"}, {"N", "Quick"}, {"P", "Pic"}, {"L", "Off"}, {"B", "Below"}, {"C", "Copy"}, {"V", "Paste"}, {"-", "Vol-"}, {"=", "Vol+"}, {"[", "Dim"}, {"]", "Light"}, {";", "Full"}, {".", "Float"}, {",", "Left"}, {"/", "Right"}};
        static const W AL[] = {{"Enter", "Next"}, {"Del", "Close"}, {"1", "Tab1"}, {"2", "Tab2"}, {"3", "Tab3"}, {"4", "Tab4"}, {"5", "Tab5"}};
        static const W PL[] = {{";", "Up"}, {",", "Left"}, {".", "Down"}, {"/", "Right"}, {"Esc", "Home"}, {"Enter", "Open"}, {"Tab", "Next"}, {"M", "More"}, {"Space", "Mark"}, {"Del", "Back"}};
        auto get = [&](const W *w, size_t n) -> const char * { for (size_t i = 0; i < n; i++) if (k == w[i].k) return w[i].t; return nullptr; };
        switch (layer) {
            case 0: return get(PL, sizeof PL / sizeof *PL);
            case 1: return get(FN, sizeof FN / sizeof *FN);
            case 2: return get(CT, sizeof CT / sizeof *CT);
            case 3: return get(OP, sizeof OP / sizeof *OP);
            default: return get(AL, sizeof AL / sizeof *AL);
        }
    }

    void keys(Rect r)
    {
        static const char *const N[] = {"On its own", "Fn", "Ctrl", "Opt", "Alt"};
        static const char *const WHAT[] = {"While nothing is being typed, these do the moving.", "Hold Fn for the orange marks and to move while typing.", "Ctrl does things in the app you're in.", "Opt is the system. A tap opens the menu. C and V are for the terminal.", "Alt switches: apps with Enter, pages with numbers."};
        Rect t = r.top(34).in(4, 3);
        for (int i = 0; i < 5; i++) {
            const Rect b = {t.x + (i ? 82 + (i - 1) * 57 : 0), t.y, i ? 54 : 79, t.h};
            const auto h = ui.hit(ui.id(N[i]), b);
            if (h.click || (h.focus && layer != i && ui.ev.t == Event::NONE && ui.keys && !ui.drawing)) layer = i, lower_dirty();
            if (ui.drawing) { ui.g.round(b, RAD, h.focus ? th.accent : layer == i ? th.sel : th.card); ui.g.text_in(b, N[i], F12, h.focus ? th.on_accent : layer == i ? th.accent : th.text, CENTER); }
        }
        if (!ui.drawing) return;
        const int kw = 22, kh = 25, x0 = (ui.w - 14 * kw) / 2, y0 = r.y + 2;
        static const int HELD[] = {-1, 28, 42, 43, 44};
        for (int raw = 0; raw < 56; raw++) {
            const Rect k = Rect{x0 + raw % 14 * kw, y0 + raw / 14 * kh, kw, kh}.in(1);
            const char *w = on(layer, raw);
            const bool held = raw == HELD[layer], mod = raw == 28 || raw == 29 || (raw >= 42 && raw <= 44);
            ui.g.round(k, 4, held ? th.accent : w ? th.sel : mod ? th.card : th.panel);
            const std::string l = key_label(raw);
            if (held) ui.g.text_in(k, l, F10, th.on_accent, CENTER);
            else if (w) { ui.g.mono(k.cx() - (int)l.size() * (l.size() > 3 ? 4 : 5) / 2, k.y + 3, l, mono_font(l.size() > 3 ? 1 : 2), th.dim); const std::string s = w; ui.g.mono(k.cx() - (int)s.size() * 2, k.y + 15, s, mono_font(1), th.text); }
            else ui.g.mono(k.cx() - (int)std::min<size_t>(l.size(), 5) * (l.size() > 3 ? 2 : 3), k.cy() - 4, l.substr(0, 5), mono_font(l.size() > 3 ? 1 : 2), th.faint);
        }
        const int y = y0 + 4 * kh + 3;
        ui.g.wrap({12, y, ui.w - 24, 60}, WHAT[layer], F12, th.text);
        ui.g.wrap({12, y + 17, ui.w - 24, 60}, layer ? "Hold it and press the other key, or tap one and then the other. Two taps and it stays." : "Esc goes home; hold it while you're typing. G0, on the side, held: power.", F10, th.dim);
    }

    void view() override
    {
        Rect r = ui.body();
        ui.first("topics");
        if (tab == 0 || open < 0) ui.tabs(r.top(28), {"Keys", "Guide"}, &tab);
        if (tab == 0) { keys(r); return; }
        if (open >= 0) {
            const Topic &t = TOPICS[open];
            Rect b = r.top(32);
            if (ui.drawing) { ui.g.fill(b, th.panel); ui.g.hline(0, b.b() - 1, ui.w, th.line); ui.g.text_in({44, b.y, ui.w - 60, b.h}, t.name, F12B, th.text); }
            if (ui.icon_button(b.left(36), I_LEFT, "back") || ui.back()) { open = -1, sc = ListState(); ui.focus("topics"); return; }
            const Rect a = {14, r.y + 6, ui.w - 28, 2000};
            const int h = ui.g.wrap(a, t.text, F12, th.text, false) + 16;
            if (ui.key(K_DOWN)) sc.off += 60;
            if (ui.key(K_UP)) sc.off -= 60;
            ui.wheel(sc, r, h);
            if (ui.drawing) { ui.g.clip = r.meet(ui.body()); ui.g.wrap({a.x, a.y - (int)sc.off, a.w, a.h}, t.text, F12, th.text); ui.scrollbar(r, sc.off, h); ui.g.clip = ui.body(); }
            return;
        }
        const int hit = ui.list("topics", r, TOPIC_N + 2, 36, st, [&](int i, Rect q, bool sel) {
            if (!i) ui.row(q, sel, I_STAR, "The tour", "", "Two minutes, step by step", 0, 0xFFB02E); else if (i > TOPIC_N) ui.row(q, sel, I_TERMINAL, "Every command", "", "whatis, man", 0, 0x3E4A60); else ui.row(q, sel, TOPICS[i - 1].icon, TOPICS[i - 1].name, "", "", 0, TOPICS[i - 1].color);
        });
        if (!hit) open_tour();
        else if (hit > TOPIC_N) launch("terminal", "whatis -w '*' 2>/dev/null | less || ls /bin", true);
        else if (hit > 0) open = hit - 1, sc = ListState();
    }
    std::vector<Hint> hints() override { return {{"arrows", "Choose"}, {"Alt 1 2", "Pages"}, {"Del", "Back"}}; }
};
}  // namespace
TANDEM_APP(help, "Help", I_HELP, 0x9B7BFF, Help, 12, 10, false, "The keys, and how things work")
