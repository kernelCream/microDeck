// MicroAI: a chat with Google's Gemini. A question is asked by a process of its own ("microai-ask"), the chats are read and written by
// another ("microai-files"); the window never waits for either.
#include "microai/ask.h"
#include "microai/page.h"
#include "core1.h"
#include "os.h"
#include "util.h"
#include "vfs.h"
#include "wm.h"
#include "../net/wifi.h"
#include <algorithm>
#include <condition_variable>
#include <deque>
#include <errno.h>
#include <map>
#include <math.h>
#include <string.h>

using namespace wm;
namespace {
constexpr uint32_t OURS = 0xF0567A;
constexpr int BAR = 34, SIDE = 12;
constexpr size_t MOST = 300;                // chats in the list
const char *const SITE = "aistudio.google.com/apikey";

struct Entry { std::string path, title; time_t at = 0; uint64_t size = 0; };
using Entries = std::vector<Entry>;

// ---------------------------------------------------------------- the files' process, and what it shares with the window
struct Shared {
    std::mutex mx;
    std::condition_variable cv;
    std::deque<std::function<void()>> todo;
    bool quit = false;
    std::function<void()> poke;            // under mx; empty once the window is gone

    std::shared_ptr<const Entries> list;
    bool key_known = false;
    std::string key, key_from;             // from: "" our own file, else where on the card it is
    std::shared_ptr<ai::Chat> opened;
    std::shared_ptr<std::string> opened_path;
    std::string trouble;

    std::map<std::string, Entry> known;    // that process's alone: what it has read already
    void told() { std::lock_guard<std::mutex> lk(mx); if (poke) poke(); }
};
using SharedP = std::shared_ptr<Shared>;

int files_main(SharedP s)
{
    for (;;) {
        std::function<void()> f;
        {
            std::unique_lock<std::mutex> lk(s->mx);
            if (s->todo.empty()) { if (s->quit) return 0; s->cv.wait_for(lk, std::chrono::milliseconds(300)); }
            if (!s->todo.empty()) f = std::move(s->todo.front()), s->todo.pop_front();
        }
        if (os::check()) return 0;
        if (f) f();
    }
}
std::string beginning(const std::string &path)   // enough of a chat for its title
{
    os::FileP f;
    std::string t;
    if (vfs::open(path, os::RD, &f)) return t;
    char b[512];
    for (long k; t.size() < 1024 && (k = f->read(b, sizeof b)) > 0;) t.append(b, (size_t)k);
    return t;
}
void find_chats(Shared &s, const std::string &dir)
{
    std::vector<std::string> names;
    vfs::list(dir, names);
    for (auto &n : names)                   // the power went between the two steps of saving it
        if (util::ends_with(n, ".md.new")) { const std::string to = n.substr(0, n.size() - 4); if (std::find(names.begin(), names.end(), to) == names.end() && !vfs::rename(dir + "/" + n, dir + "/" + to)) n = to; }
    auto l = std::make_shared<Entries>();
    for (auto &n : names) {
        if (!util::ends_with(n, ".md") || n[0] == '.') continue;
        Entry e;
        vfs::Stat st;
        e.path = dir + "/" + n;
        if (vfs::stat(e.path, &st) || !st.isreg()) continue;
        e.at = st.mtime, e.size = st.size;
        l->push_back(e);
    }
    std::sort(l->begin(), l->end(), [](const Entry &a, const Entry &b) { return a.at != b.at ? a.at > b.at : a.path > b.path; });
    if (l->size() > MOST) l->resize(MOST);
    int read = 0;
    const auto show = [&] { { std::lock_guard<std::mutex> lk(s.mx); s.list = std::make_shared<const Entries>(*l); } s.told(); };
    for (auto &e : *l) {
        Entry &k = s.known[e.path];
        if (k.at != e.at || k.size != e.size || k.title.empty()) {
            k = e, k.title = ai::read(beginning(e.path)).title;
            if (k.title.empty()) k.title = "A chat";
            if (++read % 12 == 0) { e.title = k.title; show(); if (os::check()) return; }
        }
        e.title = k.title;
    }
    show();
}

struct MicroAI : App {
    enum View : uint8_t { CHAT, CHATS, SETUP, KEY } page = CHAT;
    struct Item { bool you; std::string text, by, note; md::Doc doc; int y = 0, h = 0, w = 0; };
    SharedP s = std::make_shared<Shared>();
    std::string home, conf, chats_dir;
    // ---- this chat
    std::vector<std::unique_ptr<Item>> said;
    std::string name;
    std::shared_ptr<std::string> file = std::make_shared<std::string>();   // the files' process fills it in
    std::string draft, wanted;                // wanted: asked for from outside, or before the key was known
    ListState ls;
    float glide = 0, bar_off = 0, was_off = 0;
    int content = 0, room = 0, menu_at = -1;
    uint32_t emptied = 0;
    // ---- the question that's out
    ai::AnswerP cur;
    int pid = 0;
    uint32_t asked = 0;
    std::string swapped, trouble;
    ai::Answer::Why why = ai::Answer::NONE;
    int who = 0;
    // ---- settings
    ai::Setup set;
    bool keep = true, key_known = false;
    std::string key_from, key_typed, mind;
    std::shared_ptr<const Entries> list;
    ListState ls_chats;
    int chat_at = -1;

    // ---------------------------------------------------------------- starting and stopping
    void opened(const std::string &arg) override
    {
        home = os::self()->getenv("HOME");
        conf = home + "/.config/microai";
        const std::string base = vfs::isdir("/mnt/sd") ? "/mnt/sd/microai" : home + "/microai";
        chats_dir = base + "/chats";
        set.model = std::max(0, std::min(ai::MODELS - 1, cfg::num("microai.model", 0)));
        set.think = std::max(0, std::min(2, cfg::num("microai.think", 0)));
        keep = cfg::num("microai.keep", 1), mind = set.mind = cfg::get("microai.mind");
        s->poke = [this] { poke(); };
        auto sh = s;
        os::spawn("microai-files", "microai-files", 14 * 1024, 0, [sh] { return files_main(sh); });
        const std::string own = conf + "/key";
        ask_files([sh, own, dir = chats_dir] {
            std::string k, from, t;
            if (!vfs::read_file(own, &t, 4096)) k = util::trim(t);
            for (const char *f : {"/mnt/sd/microai/config.txt", "/mnt/sd/cartwright/config.txt"})
                if (k.empty() && !vfs::read_file(f, &t, 65536)) { k = ai::key_in(t); if (!k.empty()) from = f; }
            { std::lock_guard<std::mutex> lk(sh->mx); sh->key = k, sh->key_from = from, sh->key_known = true; }
            sh->told();
            find_chats(*sh, dir);
        });
        wanted = arg;
        lower_every = 120;
    }
    ~MicroAI() override
    {
        if (cur) stop();
        std::lock_guard<std::mutex> lk(s->mx);
        s->quit = true, s->poke = nullptr;     // what's still to be written is, first
        s->cv.notify_all();
    }
    bool event(Event &e) override { if (e.t == Event::USER) { if (!e.s.empty()) wanted = e.s; return true; } return false; }
    int period() override { return cur ? 250 : 1000; }
    bool tick() override { if (cur) hold_saver(); return cur != nullptr; }
    void ask_files(std::function<void()> f) { { std::lock_guard<std::mutex> lk(s->mx); s->todo.push_back(std::move(f)); } s->cv.notify_all(); }

    // ---------------------------------------------------------------- the chat
    bool answered() const { return !said.empty() && !said.back()->you; }
    void add(bool you, const std::string &text, const std::string &by = "") { said.emplace_back(new Item{you, text, by, "", {}}); }
    void reset() { if (cur) stop(); said.clear(), name.clear(), file = std::make_shared<std::string>(), trouble.clear(), swapped.clear(), ls = ListState(), glide = bar_off = was_off = 0; }
    void new_chat() { reset(), title("MicroAI"), page = CHAT, ui.focus("ask"); }
    void ask(const std::string &q)
    {
        if (said.empty()) name = ai::title_of(q), title(name);
        add(true, q);
        start();
        save();
    }
    void start()                               // the last thing said is the question
    {
        trouble.clear(), swapped.clear(), why = ai::Answer::NONE;
        page = CHAT, ui.focus("ask");
        who = set.model, asked = os::millis();
        layout();
        ls.vel = glide = 0, ls.off = (float)rest(), was_off = ls.off, bar_off = std::min((float)BAR, ls.off);
        const auto st = nm::status().state;
        if (st == nm::OFF || st == nm::IDLE) { fail(ai::Answer::NETWORK, st == nm::OFF ? "The Wi-Fi is off." : "There's no Wi-Fi here yet."); return; }
        std::vector<ai::Turn> t;
        for (auto &i : said) t.push_back({i->you, i->text});
        auto a = std::make_shared<ai::Answer>();
        a->model = set.model, a->poke = [this] { poke(); };
        pid = os::spawn("microai-ask", "microai-ask", 28 * 1024, 0, [a, t = std::move(t), u = set] {
            for (int i = 0; i < 75; i++) {     // it's just coming up
                const auto n = nm::status().state;
                if (n != nm::SEARCHING && n != nm::JOINING) break;
                os::sleep_ms(200);
                if (os::check()) return 1;
            }
            return ai::ask(a, t, u);
        });
        if (pid < 0) { fail(ai::Answer::OTHER, "There's no memory left to ask. Close another app."); return; }
        cur = a;
    }
    void fail(ai::Answer::Why w, const std::string &t) { cur = nullptr, why = w, trouble = t; }
    void stop()
    {
        if (!cur) return;
        os::kill(pid, os::sig::TERM);
        { std::lock_guard<std::mutex> lk(cur->mx); cur->poke = nullptr; }
        cur = nullptr;
        if (answered()) said.back()->note = "Stopped here", said.back()->w = 0, save();
        else trouble = "Stopped", why = ai::Answer::NONE;
    }
    void again()
    {
        if (cur || said.empty()) return;
        if (answered()) said.pop_back();
        if (said.empty()) return;
        ai::forget_busy(), start();
    }
    void save()
    {
        if (!keep || said.empty()) return;
        ai::Chat c;
        c.title = name;
        for (auto &i : said) c.said.push_back({i->you, i->text, i->by});
        char b[40];
        const time_t now = time(nullptr);
        struct tm tm;
        localtime_r(&now, &tm);
        strftime(b, sizeof b, "%Y-%m-%d_%H%M%S", &tm);
        auto sh = s;
        ask_files([sh, f = file, dir = chats_dir, stamp = std::string(b), text = ai::write(c)] {
            if (f->empty()) {
                vfs::mkdir(vfs::dirname(dir)), vfs::mkdir(dir);
                std::string p = dir + "/" + stamp;
                for (int n = 2; vfs::exists(p + ".md"); n++) p = dir + "/" + stamp + "-" + std::to_string(n);
                *f = p + ".md";
            }
            int e = vfs::write_file(*f + ".new", text);
            if (!e) { vfs::unlink(*f); e = vfs::rename(*f + ".new", *f); }
            if (e) { vfs::unlink(*f + ".new"); std::lock_guard<std::mutex> lk(sh->mx); sh->trouble = "The chat can't be saved: " + std::string(strerror(-e)); }
            find_chats(*sh, dir);
        });
    }
    void open_chat(const std::string &path)
    {
        auto sh = s;
        ask_files([sh, path] {
            std::string t;
            const int e = vfs::read_file(path, &t, 2 * 1024 * 1024);
            auto c = std::make_shared<ai::Chat>(ai::read(t));
            {
                std::lock_guard<std::mutex> lk(sh->mx);
                if (e || c->said.empty()) sh->trouble = e ? "It can't be read: " + std::string(strerror(-e)) : "There's nothing in that chat";
                else sh->opened = c, sh->opened_path = std::make_shared<std::string>(path);
            }
            sh->told();
        });
    }
    // what the other processes have brought
    void take()
    {
        std::shared_ptr<ai::Chat> c;
        std::shared_ptr<std::string> path;
        std::string t;
        {
            std::lock_guard<std::mutex> lk(s->mx);
            list = s->list;
            if (s->key_known && !key_known) key_known = true, set.key = s->key, key_from = s->key_from;
            c = std::move(s->opened), path = std::move(s->opened_path), t = std::move(s->trouble);
            s->opened = nullptr, s->opened_path = nullptr, s->trouble.clear();
        }
        if (!t.empty()) toast(t, I_WARNING);
        if (c) {
            reset();
            for (auto &q : c->said) add(q.you, q.text, q.by);
            name = c->title, file = path, page = CHAT, title(name), ui.focus("ask");
            layout();
            ls.off = was_off = (float)rest(), bar_off = 0;
        }
        if (!wanted.empty() && key_known && !set.key.empty()) { const std::string q = std::move(wanted); wanted.clear(); new_chat(), ask(q); }
        if (!cur) return;
        ai::Answer::State st;
        std::string end;
        bool more = false;
        {
            std::lock_guard<std::mutex> lk(cur->mx);
            st = cur->state, who = cur->model, swapped = cur->swapped, end = cur->trouble, why = cur->why;
            if (!cur->text.empty()) {
                if (!answered()) add(false, "", ai::MODEL[who].name);
                Item &i = *said.back();
                if (i.text.size() != cur->text.size()) i.text.append(cur->text, i.text.size(), std::string::npos), more = true;
            }
        }
        const bool over = st == ai::Answer::DONE || st == ai::Answer::FAILED;
        if (more || over) {
            const bool follow = said.size() > 1 && ls.off > (float)rest() + 4 && ls.off + (float)room >= (float)content - 4;   // somebody went down to the end: stay there
            if (answered()) { Item &i = *said.back(); const int w = wide(); i.doc.set(i.text, w, i.w == w, !over), i.w = w; if (over) i.note = end; }
            if (st == ai::Answer::FAILED) trouble = end;
            layout();
            if (follow && glide == 0) ls.off = (float)std::max(0, content - room);
        }
        if (!over) return;
        { std::lock_guard<std::mutex> lk(cur->mx); cur->poke = nullptr; }
        cur = nullptr;
        if (answered()) save();
        if (!focused()) notify("MicroAI", (answered() ? "Answered: " : "No answer: ") + name, I_SPARK, "microai");
    }

    // ---------------------------------------------------------------- where everything is
    int wide() const { return std::max(60, ui.w - 2 * SIDE); }
    int rest() const { for (size_t i = said.size(); i--;) if (said[i]->you) return i ? said[i]->y - 8 : 0; return 0; }   // the last question at the top
    bool names(size_t i) const   // over an answer that isn't from whom one would think
    {
        const Item &q = *said[i];
        if (q.you || q.by.empty()) return false;
        for (size_t k = i; k--;) if (!said[k]->you) return said[k]->by != q.by;
        return q.by != ai::MODEL[set.model].name;
    }
    int tail_h() const { return !trouble.empty() ? 20 + ui_wrap(trouble) + 44 : cur && !answered() ? 40 : !said.empty() && said.back()->you && !cur ? 48 : 0; }
    int ui_wrap(const std::string &t) const { Gfx g(nullptr, 0, 0); return g.wrap({0, 0, wide(), 1000}, t, F12, 0, false); }
    int tail_y = 0;
    void layout()
    {
        const int w = wide();
        int y = BAR + 8;
        for (size_t k = 0; k < said.size(); k++) {
            Item &i = *said[k];
            if (i.w != w) { if (i.you) i.doc.plain(i.text, w * 4 / 5 - 18); else i.doc.set(i.text, w, false, cur && k + 1 == said.size()); i.w = w; }
            i.y = y;
            i.h = i.you ? i.doc.height + 10 : (names(k) ? 16 : 0) + i.doc.height + (i.note.empty() ? 0 : 18);
            y += i.h + (i.you ? 8 : 10);
        }
        tail_y = y, y += tail_h() + 4;
        room = ui.h - box_h();
        content = said.empty() ? 0 : std::max(y, rest() + room);
    }
    int box_h() { return 12 + std::max(24, 6 + F12.h * std::max(1, std::min(5, ui.lines_of(draft, ui.w - 50)))); }

    // ---------------------------------------------------------------- the pages
    void view() override
    {
        take();
        if (key_known && set.key.empty() && page != SETUP) page = KEY;
        switch (page) {
            case CHAT: page_chat(); break;
            case CHATS: page_chats(ui.body()); break;
            case SETUP: page_setup(ui.body()); break;
            case KEY: page_key(ui.body()); break;
        }
    }
    bool head(Rect &r, const std::string &t, bool can = true)   // true: back
    {
        Rect b = r.top(BAR);
        if (ui.drawing) { ui.g.fill(b, th.panel); ui.g.hline(0, b.b() - 1, ui.w, th.line); ui.g.text_in({can ? 44 : 12, b.y, ui.w - 90, b.h}, t, F12B, th.text); }
        return can && (ui.icon_button(b.left(38), I_LEFT, "back") || ui.back());
    }
    void go(View v)
    {
        page = v, ui.unfocus();
        if (v == CHATS) { ls_chats = ListState(); auto sh = s; ask_files([sh, dir = chats_dir] { find_chats(*sh, dir); }); }
        if (v == KEY) key_typed.clear();
        if (v == CHAT) ui.focus("ask");
    }
    void send()
    {
        if (util::trim(draft).empty()) return;
        if (cur) { toast("Wait for the answer, or stop it", I_CLOCK); return; }
        if (!key_known) { wanted = draft, draft.clear(); return; }
        std::string q = draft;
        while (isspace((uint8_t)q.back())) q.pop_back();
        draft.clear(), ask(q);
    }
    void copy(const std::string &t, const char *what) { clip_set(t), toast(what, I_COPY); }

    void page_chat()
    {
        Gfx &g = ui.g;
        layout();
        ui.first("ask");
        const Rect box = {0, ui.h - box_h(), ui.w, box_h()}, r = {0, 0, ui.w, box.y};
        const bool modal = ui.modal();
        const float most = (float)std::max(0, content - r.h);
        const auto by = [&](float d) { glide = std::max(-ls.off, std::min(most - ls.off, glide + d)), ls.vel = 0, ui.anim = true; };

        // ---- keys for the page; while something is written only those that aren't letters
        if (!modal) {
            const bool calm = draft.empty(), here = ui.focused("ask");
            if (here && ls.off + glide > 0.5f && ui.key(K_UP)) by(ui.ev.key.repeat ? -40 : -56);
            else if (here && ls.off + glide < most - 0.5f && ui.key(K_DOWN)) by(ui.ev.key.repeat ? 40 : 56);
            else if (ui.key(K_PGDN) || (calm && !said.empty() && ui.plain(' '))) by((float)r.h - 34);
            else if (ui.key(K_PGUP)) by(-(float)r.h + 34);
            else if (calm && !said.empty() && ui.key(K_HOME)) by(-1e6f);
            else if (calm && !said.empty() && ui.key(K_END)) by(1e6f);
            else if (ui.key('n', M_CTRL)) { new_chat(); return; }
            else if (ui.key('o', M_CTRL)) { go(CHATS); return; }
            else if (ui.key('r', M_CTRL)) { again(); return; }
            else if (ui.key('c', M_CTRL)) { for (size_t i = said.size(); i--;) if (!said[i]->you) { copy(said[i]->text, "Copied the answer"); break; } }
            else if (calm && emptied && os::millis() - emptied < 700 && ui.key(K_BKSP)) emptied = os::millis();   // one Del too many isn't "home"
        }
        if (ui.ev.t == Event::DOWN) glide = 0;
        if (glide != 0) {
            if (ui.ev.t == Event::TICK) { const float d = fabsf(glide) < 3 ? glide : glide * 0.3f; ls.off += d, glide -= d; if (fabsf(glide) < 0.5f) glide = 0; }
            ui.anim = true;
        }
        ui.wheel(ls, r, content);
        const float moved = ls.off - was_off;
        was_off = ls.off;
        bar_off = std::max(0.0f, std::min({(float)BAR, bar_off + moved, ls.off}));
        const int shown = BAR - (int)bar_off, up = (int)ls.off;

        // ---- what was said
        ui.limit(r);
        if (ui.drawing) g.clip = r;
        if (said.empty()) nothing(r);
        for (size_t k = 0; k < said.size(); k++) {
            const Item &i = *said[k];
            const Rect at = {SIDE, r.y + i.y - up, wide(), i.h};
            if (at.b() < r.y || at.y > r.b()) continue;
            const Ui::Hit h = ui.hit(5000 + (uint32_t)k, at, false);
            if (h.hold && !(cur && k + 1 == said.size())) message_menu((int)k);
            if (!ui.drawing) continue;
            if (i.you) {
                const int w = i.doc.widest() + 18;
                const Rect b = {at.r() - w, at.y, w, at.h};
                g.round(b, 9, h.down ? th.press : th.sel);
                i.doc.draw(g, b.x + 9, b.y + 5, th.text);
                continue;
            }
            int y = at.y;
            if (names(k)) g.text(at.x, y, i.by, F10, th.dim), y += 16;
            i.doc.draw(g, at.x, y, th.text);
            if (!i.note.empty()) g.text(at.x, y + i.doc.height, i.note, F10, th.dim, at.w);
        }
        if (!said.empty()) after({SIDE, r.y + tail_y - up, wide(), tail_h()});
        if (ui.drawing) ui.scrollbar({r.x, r.y + shown, r.w - 1, r.h - shown}, ls.off, content), g.clip = ui.body();
        ui.limit(ui.body());

        // ---- the bar over it
        if (shown > 0 && page == CHAT) {
            Rect b = {0, -(int)bar_off, ui.w, BAR};
            if (ui.drawing) { g.fill(b, th.panel); g.hline(0, b.b() - 1, b.w, th.line); }
            ui.limit({0, 0, ui.w, shown});
            const bool all = ui.icon_button(b.left(38), I_MENU, "chats"), setup = ui.icon_button(b.right(36), I_SETTINGS, "setup"), fresh = ui.icon_button(b.right(36), I_PLUS, "new", false, !said.empty());
            ui.limit(ui.body());
            if (ui.drawing) g.text_in(b.in(6, 0), said.empty() ? "MicroAI" : name, F12B, th.text);
            if (all) { go(CHATS); return; }
            if (setup) { go(SETUP); return; }
            if (fresh) { new_chat(); return; }
        }
        // ---- what's being written
        if (ui.drawing) { g.fill(box, th.panel); g.hline(0, box.y, box.w, th.line); }
        const bool had = !draft.empty();
        const bool sending = ui.icon_button({box.r() - 40, box.b() - 36, 36, 32}, cur ? I_STOP : I_SEND, "send", cur || had, cur || had);
        ui.area({6, box.y + 6, ui.w - 50, box.h - 12}, "ask", &draft, cur ? "Enter stops it" : said.empty() ? "Write here" : "Ask more");
        if (had && draft.empty()) emptied = os::millis();
        if (cur && (sending || (ui.submitted && draft.empty()))) { if (os::millis() - asked > 800) stop(); }   // not by the Enter that sent it
        else if (sending || ui.submitted) send();
        int m;
        if (ui.picked("message", &m)) picked_message(m);
    }
    void nothing(Rect r)   // a chat that hasn't begun
    {
        const int n = list ? std::min({(int)list->size(), 3, (r.h - BAR - 58) / 30}) : 0;
        int y = BAR + (n > 0 ? 10 : (r.h - BAR) / 2 - 26);
        if (ui.drawing) {
            ui.g.text_in({0, y, ui.w, 24}, "Ask anything", F20, th.text, CENTER);
            const auto st = nm::status().state;
            ui.g.text_in({0, y + 24, ui.w, 14}, st == nm::OFF || st == nm::IDLE ? "It needs Wi-Fi" : ai::MODEL[set.model].name, F10, th.dim, CENTER);
        }
        y += 46;
        for (int i = 0; i < n; i++) {
            const Entry &e = (*list)[(size_t)i];
            const Rect q = {SIDE - 6, y + i * 30, ui.w - 2 * SIDE + 12, 30};
            const Ui::Hit h = ui.hit(6000 + (uint32_t)i, q);
            if (h.click) { open_chat(e.path); return; }
            if (!ui.drawing) continue;
            if (h.focus || h.down) ui.g.round(q.in(0, 1), RAD, h.focus ? th.sel : th.press);
            ui.g.icon(q.x + 8, q.cy() - 8, I_SPEECH, h.focus ? th.accent : th.dim);
            const std::string t = when(e.at);
            const int tw = text_w(t, F10);
            ui.g.text_in({q.x + 32, q.y, q.w - 48 - tw, q.h}, e.title, F12, th.text);
            ui.g.text_in({q.r() - 8 - tw, q.y, tw, q.h}, t, F10, th.dim);
        }
    }
    static std::string when(time_t t)
    {
        const time_t now = time(nullptr);
        if (t < 1000000000) return "";
        struct tm a, b;
        localtime_r(&t, &a), localtime_r(&now, &b);
        if (a.tm_year == b.tm_year && a.tm_yday == b.tm_yday) return clock_text(t);
        static const char *const M[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
        return os::format("%s %d", M[a.tm_mon], a.tm_mday) + (a.tm_year == b.tm_year ? "" : os::format(", %d", a.tm_year + 1900));
    }
    std::string busy_text() const { return os::format("Thinking %d s", (int)((os::millis() - asked) / 1000)); }
    void after(Rect r)   // under the last thing said: how it's going, or what went wrong
    {
        if (cur && !answered()) {
            if (!ui.drawing) return;
            ui.g.text(r.x, r.y, busy_text(), F12, th.dim);
            if (!swapped.empty()) ui.g.text(r.x, r.y + 18, swapped + (swapped.compare(0, strlen(ai::MODEL[who].name), ai::MODEL[who].name) == 0 ? ". Trying again" : ". Asking " + std::string(ai::MODEL[who].name)), F10, th.dim, r.w);
            return;
        }
        if (cur || (trouble.empty() && !said.back()->you)) return;
        int y = r.y;
        if (!trouble.empty()) y += ui.g.wrap({r.x, y, r.w, 200}, trouble, F12, th.dim, ui.drawing) + 8;
        const bool wifi = why == ai::Answer::NETWORK && nm::status().state != nm::ONLINE;
        int x = r.x;
        if (wifi) { if (ui.button({x, y, 96, 34}, "Wi-Fi", I_WIFI3)) launch("settings", "wifi"); x += 104; }
        if (why == ai::Answer::KEY) { if (ui.button({x, y, 96, 34}, "The key", I_KEY)) { go(KEY); return; } x += 104; }
        if (ui.button({x, y, 112, 34}, "Ask again", I_REFRESH)) again();
    }
    void message_menu(int k)
    {
        const Item &i = *said[(size_t)k];
        menu_at = k;
        if (i.you) { ui.open_menu("message", "Your question", {"Copy", "Change it"}, {I_COPY, I_EDIT}); return; }
        std::vector<std::string> v = {"Copy"};
        std::vector<Icon> c = {I_COPY};
        if (!md::code_in(i.text).empty()) v.push_back("Copy the code"), c.push_back(I_TERMINAL);
        if (k + 1 == (int)said.size()) v.push_back("Ask again"), c.push_back(I_REFRESH);
        ui.open_menu("message", "The answer", v, c);
    }
    void picked_message(int m)
    {
        if (menu_at < 0 || menu_at >= (int)said.size()) return;
        const Item &i = *said[(size_t)menu_at];
        const std::string code = i.you ? "" : md::code_in(i.text);
        if (m == 0) copy(i.text, i.you ? "Copied the question" : "Copied the answer");
        else if (i.you) {                       // back into the box; what came after it goes
            if (cur) stop();
            draft = i.text, said.resize((size_t)menu_at), trouble.clear(), ui.focus("ask");
            layout(), ls.off = was_off = (float)std::max(0, content - room), bar_off = 0;
        } else if (m == 1 && !code.empty()) copy(code, "Copied the code");
        else again();
    }

    // ---- the chats there have been
    void page_chats(Rect r)
    {
        if (head(r, "Chats")) { go(CHAT); return; }
        if (ui.icon_button({ui.w - 38, 0, 36, BAR - 1}, I_PLUS, "new") || ui.key('n', M_CTRL)) { new_chat(); return; }
        ui.first("list");
        const int n = list ? (int)list->size() : 0;
        if (!n) { if (ui.drawing) ui.g.text_in({0, r.y + 40, ui.w, 20}, !list ? "Looking" : keep ? "The chats you have are kept here" : "Chats aren't kept: see the settings", F12, th.dim, CENTER); return; }
        int held = -1;
        const int k = ui.list("list", r, n, 36, ls_chats, [&](int i, Rect q, bool sel) { const Entry &e = (*list)[(size_t)i]; ui.row(q, sel, I_SPEECH, e.title.empty() ? "\xE2\x80\xA6" : e.title, "", when(e.at)); }, &held);
        if (k >= 0) { open_chat((*list)[(size_t)k].path); return; }
        if (held < 0 && ui.key(K_DEL)) held = ls_chats.sel;
        if (held >= 0) chat_at = held, chat_path = (*list)[(size_t)held].path, chat_name = (*list)[(size_t)held].title, ui.open_menu("chat", chat_name, {"Open", "Delete"}, {I_SPEECH, I_TRASH});
        int m;
        if (ui.picked("chat", &m)) { if (m == 0) open_chat(chat_path); else ui.ask("delete", "Delete this chat?", chat_name, "Delete", true); }
        if (ui.agreed("delete")) {
            auto sh = s;
            ask_files([sh, p = chat_path, f = file, dir = chats_dir] {
                const int e = vfs::unlink(p);
                if (e) { std::lock_guard<std::mutex> lk(sh->mx); sh->trouble = "It can't be deleted: " + std::string(strerror(-e)); }
                else { sh->known.erase(p); if (*f == p) f->clear(); }
                find_chats(*sh, dir);
            });
        }
    }
    std::string chat_path, chat_name;

    // ---- settings
    void page_setup(Rect r)
    {
        const bool out = head(r, "MicroAI");
        Ui::Form f;
        ui.form_begin(f, "setup", r);
        ui.form_title(f, "Answers");
        int m = set.model, t = set.think;
        if (ui.form_choice(f, "Model", &m, {"Gemini 3.8 Flash", "Gemini 3.6 Flash", "Gemini 3.5 Flash-Lite"})) set.model = m, ai::forget_busy(), cfg::set("microai.model", m);
        if (ui.form_choice(f, "Thinking", &t, {"Quick", "Longer", "Longest"})) set.think = t, cfg::set("microai.think", t);
        ui.form_text(f, "When a model is busy or used up for the day, the next one answers, and it says so.");
        if (ui.form_field(f, "Remember", &mind, "I live in Lisbon")) set.mind = mind;
        ui.form_text(f, "Something it should know in every chat: who you are, how you like your answers.");
        ui.form_title(f, "Chats");
        if (ui.form_toggle(f, "Keep my chats", &keep, chats_dir.compare(0, 7, "/mnt/sd") == 0 ? "On the card, in microai/chats" : "In your home folder, in microai/chats")) cfg::set("microai.keep", keep);
        ui.form_title(f, "Google");
        const bool key = ui.form_item(f, I_KEY, "Key", set.key.empty() ? "None" : key_from.empty() ? "Yours" : "From the card");
        ui.form_text(f, "Your questions go to Google. With a free key it may use them to improve its products, so leave out what's private.");
        ui.form_end(f);
        if (key) { keep_mind(), go(KEY); return; }
        if (out) keep_mind(), go(CHAT);
    }
    void keep_mind() { if (cfg::get("microai.mind") != mind) cfg::set("microai.mind", mind); }

    // ---- the key
    void page_key(Rect r)
    {
        const bool first = set.key.empty();
        if (head(r, first ? "MicroAI" : "Google key", !first)) { go(SETUP); return; }
        if (first && ui.icon_button({ui.w - 38, 0, 36, BAR - 1}, I_SETTINGS, "setup")) { go(SETUP); return; }
        if (key_typed.empty() && ui.key(K_BKSP)) { if (ui.ev.key.repeat) return; if (first) go_home(); else go(SETUP); return; }   // nothing typed: Del is back, as everywhere
        ui.first("key");
        int y = r.y + 8;
        y += ui.g.wrap({SIDE, y, wide(), 80}, "MicroAI asks Google's Gemini. That's free with a key of your own, from this page on a computer or a phone:", F12, th.dim, ui.drawing) + 4;
        if (ui.drawing) ui.g.text_in({0, y, ui.w, 18}, SITE, F12B, th.accent, CENTER);
        y += 26;
        const bool typed = ui.field({SIDE, y, wide() - 74, 34}, "key", &key_typed, "The key") || !key_typed.empty();
        const std::string k = util::trim(key_typed);
        const bool ok = k.size() >= 20 && k.find(' ') == std::string::npos;
        const bool press = ui.button({ui.w - SIDE - 66, y, 66, 34}, "Save", I_NONE, true, ok) || (ok && ui.submitted);
        y += 42;
        ui.g.wrap({SIDE, y, wide(), 60}, typed && !ok ? "A key is about 40 to 60 letters and figures, without spaces." : "Or put it on the SD card, in microai/config.txt, as a line that says gemini_key = and then the key.", F10, th.dim, ui.drawing);
        if (!press) return;
        set.key = k, key_from.clear(), key_typed.clear();
        auto sh = s;
        ask_files([sh, k, up = home + "/.config", dir = conf] {
            vfs::mkdir(up), vfs::mkdir(dir, 0700);
            const int e = vfs::write_file(dir + "/key", k + "\n", false, 0600);
            if (!e) return;
            { std::lock_guard<std::mutex> lk(sh->mx); sh->trouble = "The key can't be saved: " + std::string(strerror(-e)); }
            sh->told();
        });
        toast("The key is kept", I_KEY);
        if (!trouble.empty() && why == ai::Answer::KEY) { page = CHAT; again(); return; }
        go(CHAT);
    }

    // ---------------------------------------------------------------- Core 1: what's being written, large; or how it's going
    static void chips(Gfx &g, const std::vector<std::pair<const char *, const char *>> &v)
    {
        const int rows = ((int)v.size() + 2) / 3;
        for (int i = 0; i < (int)v.size(); i++) {
            const int kx = 6 + i % 3 * 78, ky = LH - 1 - (rows - i / 3) * 17, kw = text_w(v[(size_t)i].first, F10) + 8;
            g.round({kx, ky, kw, 14}, 4, th.card);
            g.text_in({kx, ky, kw, 14}, v[(size_t)i].first, F10, th.accent, CENTER);
            g.text(kx + kw + 4, ky, v[(size_t)i].second, F10, th.dim, 76 - kw - 4);
        }
    }
    bool lower(Gfx &g) override
    {
        if (page != CHAT || (said.empty() && draft.empty())) return false;
        g.fill(th.bg);
        const int w = LW - 16;
        if (!draft.empty()) {
            const std::vector<int> v = text_lines(draft, w - 2, F16);
            const int n = (int)v.size() - 1, fit = (LH - 26) / F16.h, cursor = std::min((int)draft.size(), ui.focused("ask") ? ui.cursor() : (int)draft.size());
            int at = n - 1;
            while (at > 0 && v[(size_t)at] > cursor) at--;
            const int from = n <= fit ? 0 : std::max(0, std::min(n - fit, at - fit + 1));
            for (int i = from; i < n && i < from + fit; i++) {
                std::string l = draft.substr((size_t)v[(size_t)i], (size_t)(v[(size_t)i + 1] - v[(size_t)i]));
                if (!l.empty() && l.back() == '\n') l.pop_back();
                const int y = 4 + (i - from) * F16.h;
                g.text(8, y, l, F16, th.text);
                if (i == at) g.fill({8 + text_w(l.substr(0, (size_t)std::max(0, cursor - v[(size_t)i])), F16), y + 1, 2, F16.h - 2}, th.accent);
            }
            const int kw = text_w("Enter", F10) + 8, sw = text_w("Shift Enter", F10) + 8, y = LH - 18;
            g.round({6, y, kw, 14}, 4, th.card), g.text_in({6, y, kw, 14}, "Enter", F10, th.accent, CENTER), g.text(10 + kw, y, "Send", F10, th.dim);
            g.round({84, y, sw, 14}, 4, th.card), g.text_in({84, y, sw, 14}, "Shift Enter", F10, th.accent, CENTER), g.text(88 + sw, y, "New line", F10, th.dim);
            return true;
        }
        const Item *q = nullptr;
        for (auto &i : said) if (i->you) q = i.get();
        int words = 0;
        if (answered()) { bool in = false; for (char c : said.back()->text) { const bool l = (uint8_t)c > ' '; words += l && !in, in = l; } }
        g.text(8, 6, answered() ? said.back()->by : ai::MODEL[who].name, F10, th.dim, w - 70);
        if (words) g.text_in({LW - 88, 5, 80, 14}, os::format("%d words", words), F10, th.dim, RIGHT);
        g.text(8, 21, cur ? answered() ? "Writing" : busy_text() : !trouble.empty() ? trouble : answered() ? "Your answer" : "Not answered", F16, cur ? th.accent : th.text, w);
        if (q) g.wrap({8, 45, w, 44}, q->text.substr(0, 400), F12, th.dim);
        if (cur) chips(g, {{"Enter", "Stop"}, {"; .", "Scroll"}, {"Space", "Page"}});
        else chips(g, {{"letters", "Ask"}, {"; .", "Scroll"}, {"Space", "Page"}, {"Ctrl N", "New"}, {"Ctrl O", "Chats"}, {"Ctrl R", "Again"}});
        return true;
    }
    std::vector<Hint> hints() override
    {
        if (page == CHATS) return {{"arrows", "Choose"}, {"Enter", "Open"}, {"m", "Delete"}, {"Ctrl N", "A new chat"}, {"Del", "Back"}};
        if (page == SETUP) return {{"arrows", "Choose"}, {"Enter", "Change"}, {"Del", "Back"}};
        if (page == KEY) return {{"letters", "The key"}, {"Ctrl V", "Paste it"}, {"Enter", "Save"}};
        return {{"letters", "Your question"}, {"Enter", "Send"}, {"arrows", "An earlier chat"}, {"Ctrl O", "All your chats"}};
    }
};
}  // namespace
TANDEM_APP(microai, "MicroAI", I_SPARK, OURS, MicroAI, 20, 3, false, "Ask anything: a chat with Google's Gemini, over Wi-Fi with a free key")
