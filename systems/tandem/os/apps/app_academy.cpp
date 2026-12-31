// Academy: free courses from Wikibooks on the card, read like a book. The card is read by a process of its own
// ("academy-read"): catalogue, lessons, pictures, searches. The window never waits for it.
#include "academy/page.h"
#include "core1.h"
#include "os.h"
#include "port.h"
#include "users.h"
#include "util.h"
#include "wm.h"
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <ctype.h>
#include <deque>
#include <math.h>
#include <mutex>
#include <string.h>

using namespace wm;
namespace {
using namespace academy;

const char *const CARD = "/mnt/sd";
const std::string PACK = std::string(CARD) + "/academy", PROGRESS = std::string(CARD) + "/academy_progress.txt";
constexpr int BAR = 34, TAIL = 104;
constexpr uint32_t OURS = 0x4F7BFF;

struct Listing { int id = -1; std::string name; int total = 0; std::vector<Subject> subs; std::vector<Brief> books; bool whole = false; };

// ---------------------------------------------------------------- what the window and the reader share
struct Shared {
    std::mutex mx;
    std::condition_variable cv;
    std::deque<std::function<void()>> todo;
    bool quit = false;
    std::atomic<uint32_t> news{0}, lesson_want{0}, find_want{0}, list_want{0}, book_want{0};
    std::function<void()> poke;            // under mx; empty once the window is gone

    Pack pack;                             // the reader's alone
    Shelf shelf;

    // what it has found
    enum { LOOKING, NONE, HERE } state = LOOKING;
    int books = 0, pages = 0;
    std::string built;
    std::vector<Subject> fields;
    std::string progress;
    bool progress_read = false;            // false: it's there and can't be read, so it isn't written either
    std::shared_ptr<const Lesson> lesson;
    std::shared_ptr<const Book> lesson_book, book;
    uint32_t lesson_n = 0, book_n = 0;
    int lesson_result = 0;
    std::shared_ptr<const Listing> list;
    std::shared_ptr<const std::vector<Brief>> best, mine;
    int best_done = 0;                     // of all the courses, percent
    std::vector<Hit> hits;
    std::string hits_for;

    void told() { news++; std::lock_guard<std::mutex> lk(mx); if (poke) poke(); }
};
using SharedP = std::shared_ptr<Shared>;

std::string best_path() { return std::string("/home/") + users::DEFAULT_USER + "/.cache/academy-best"; }
// The finished courses are found by looking at every one, a few at a time while there's nothing else to do; then they're kept.
struct BestScan {
    int at = 0;
    bool done = false;
    std::vector<Brief> v;
    void sort() { std::sort(v.begin(), v.end(), [](const Brief &a, const Brief &b) { return a.status != b.status ? a.status > b.status : a.id < b.id; }); }
    std::string stamp(const Pack &p) const { return os::format("%s %d", p.built.c_str(), p.books); }
    bool load(const Pack &p)
    {
        std::string t;
        if (vfs::read_file(best_path(), &t) || t.compare(0, t.find('\n'), stamp(p))) return false;
        for (size_t a = t.find('\n') + 1; a < t.size();) {
            const size_t e = std::min(t.find('\n', a), t.size());
            Brief b;
            int st, used = 0;
            if (sscanf(t.c_str() + a, "%d %d %d %d %n", &b.id, &st, &b.lessons, &b.field, &used) == 4 && b.id >= 0 && b.id < p.books) b.status = (uint8_t)st, b.title = t.substr(a + (size_t)used, e - a - (size_t)used), v.push_back(b);
            a = e + 1;
        }
        return done = !v.empty();
    }
    void step(Pack &p)
    {
        for (int k = 0; k < 12 && at < p.books; k++, at++) { Brief b; if (p.brief(at, &b) && (b.status == ST_COMPLETE || b.status == ST_FEATURED) && b.lessons > 1) v.push_back(b); }
        if (at < p.books) return;
        done = true, sort();
        std::string t = stamp(p) + "\n";
        for (auto &b : v) t += os::format("%d %d %d %d %s\n", b.id, b.status, b.lessons, b.field, b.title.c_str());
        const std::string f = best_path();
        vfs::mkdir(f.substr(0, f.rfind('/')));
        vfs::write_file(f, t);
    }
};

int read_main(SharedP s)
{
    BestScan best;
    bool asked = false;
    for (;;) {
        std::function<void()> f;
        const bool idle = s->pack.ok() && !best.done;
        {
            std::unique_lock<std::mutex> lk(s->mx);
            if (s->quit) return 0;
            if (s->todo.empty() && !idle) { Picture p; lk.unlock(); const bool some = s->shelf.next(&p); lk.lock(); if (!some && s->todo.empty() && !s->quit) s->cv.wait_for(lk, std::chrono::milliseconds(300)); }
            if (s->quit) return 0;
            if (!s->todo.empty()) f = std::move(s->todo.front()), s->todo.pop_front();
        }
        if (os::check()) return 0;
        if (f) { f(); continue; }
        Picture p;
        if (s->pack.ok() && s->shelf.next(&p)) {
            auto m = std::make_shared<Image>();
            m->id = p.id, m->w = p.w, m->h = p.h, m->mask = p.mask, m->px = s->pack.picture(p.ref, p.w, p.h);
            s->shelf.put(m), s->told();
            continue;
        }
        if (idle) {
            if (!asked) asked = true, best.load(s->pack);
            const int was = best.at * 20 / std::max(1, s->pack.books);
            if (!best.done) best.step(s->pack);
            const bool now = best.done || was != best.at * 20 / s->pack.books;
            if (now) {
                { std::lock_guard<std::mutex> lk(s->mx); s->best = std::make_shared<const std::vector<Brief>>(best.v), s->best_done = best.done ? 100 : best.at * 100 / s->pack.books; }
                s->told();
            }
        }
    }
}

// ---------------------------------------------------------------- the look of a subject
struct FieldLook { const char *name; Icon icon; uint32_t color; };
FieldLook field_look(const std::string &n)
{
    static const FieldLook L[] = {{"Computing", I_CHIP, 0x2FA8F5}, {"Social sciences", I_USER, 0xF58A3C}, {"Humanities", I_PILLAR, 0xD96BD0}, {"Miscellaneous", I_DICE, 0x7F8CA8},
                                  {"Science", I_FLASK, 0x2DBE7F}, {"Languages", I_SPEECH, 0xF05A7A}, {"Standard curricula", I_ACADEMY, 0x5B6CFF}, {"Engineering", I_SETTINGS, 0x8A7BFF},
                                  {"Mathematics", I_SIGMA, 0x18B5C4}, {"Wikijunior", I_STAR, 0xFFB02E}, {"", I_BOOK, 0x7F8CA8}};
    for (auto &l : L) if (n == l.name) return l;
    return L[10];
}
std::string many(int n, const char *what)   // "3,075 courses"
{
    const std::string s = n > 999 ? os::format("%d,%03d", n / 1000, n % 1000) : std::to_string(n);
    return *what ? s + " " + what + (n == 1 ? "" : "s") : s;
}

struct Academy : App {
    enum View : uint8_t { HOME, SUBJECT, COURSE, READ, CONTENTS, SEARCH, SETUP, PICTURE } page = HOME;
    struct Place { View v = HOME; int id = -1; uint32_t at = 0; ListState ls; };
    SharedP s = std::make_shared<Shared>();
    int pid = 0;
    uint32_t seen = 0;
    std::vector<Place> before;             // where Del goes back to

    // ---- what's here
    int state = Shared::LOOKING, books = 0, pages = 0, best_done = 0;
    std::string built;
    std::vector<Subject> fields;
    Progress pr;
    bool pr_ok = false, pr_here = false, pr_changed = false;
    std::shared_ptr<const Listing> list;
    std::shared_ptr<const Book> book, lesson_book;   // on its page; the one the lesson is in
    std::shared_ptr<const std::vector<Brief>> best, mine;
    int subject_id = -1, course_id = -1;
    std::string subject_name;

    // ---- the lesson
    std::shared_ptr<const Lesson> lesson;
    struct { bool on = false; int page = -1; uint32_t at = 0, t0 = 0; bool push = false; } opening;
    struct { int page = -1, w = 0, size = 0; } setting;   // being set again: another width or size
    int size = 1, paper = 0;               // paper: 0 as the system, 1 light, 2 dark
    ListState rd;
    float glide = 0, bar_off = 0, was_off = 0;
    int mark = -1, tap_x = 0, tap_y = 0;
    Page sheet;
    uint32_t touched = 0, saved_at = 0;
    Picture big = {};                      // PICTURE: at its own size
    float px = 0, py = 0;
    int fx = 0, fy = 0;
    bool panning = false;

    int tab = 0, ctab = 0;
    ListState ls_learn, ls_fields, ls_best, ls_subject, ls_course, ls_heads, ls_lessons, ls_found;
    std::string typed;

    // ---------------------------------------------------------------- starting and stopping
    void opened(const std::string &arg) override
    {
        size = std::max(0, std::min(2, cfg::num("academy.text", 1))), paper = cfg::num("academy.paper", 0);
        s->poke = [this] { poke(); };
        auto sh = s;
        pid = os::spawn("academy-read", "academy-read", 14 * 1024, 0, [sh] { return read_main(sh); });
        look();
        if (!arg.empty()) open_search(arg);
        touched = os::millis();
    }
    ~Academy() override
    {
        keep_place();
        if (pr_changed && pr_ok) write_progress(pr.text());
        std::lock_guard<std::mutex> lk(s->mx);
        s->quit = true, s->poke = nullptr;
        s->lesson_want++, s->find_want++, s->list_want++, s->book_want++;
        s->cv.notify_all();
    }
    void ask(std::function<void()> f) { { std::lock_guard<std::mutex> lk(s->mx); s->todo.push_back(std::move(f)); } s->cv.notify_all(); }
    void look()
    {
        auto sh = s;
        ask([sh] {
            const bool ok = sh->pack.ok() || sh->pack.open(PACK);
            std::string t;
            int e = vfs::read_file(PROGRESS, &t);
            if (e == -ENOENT) e = vfs::read_file(PROGRESS + ".new", &t);   // the power went between the two steps of writing it
            std::vector<Subject> f;
            Subject root, q;
            if (ok && sh->pack.subject(0, &root)) for (int k : root.subs) if (sh->pack.subject(k, &q)) f.push_back(q);
            {
                std::lock_guard<std::mutex> lk(sh->mx);
                sh->state = ok ? Shared::HERE : Shared::NONE, sh->books = sh->pack.books, sh->pages = sh->pack.pages, sh->built = sh->pack.built, sh->fields = f;
                sh->progress = t, sh->progress_read = !e || e == -ENOENT;
            }
            sh->told();
        });
    }
    static void write_progress(const std::string &t)   // whole or not at all
    {
        if (vfs::write_file(PROGRESS + ".new", t)) return;
        vfs::unlink(PROGRESS), vfs::rename(PROGRESS + ".new", PROGRESS);
    }
    void save_progress() { if (!pr_ok || !pr_changed) return; pr_changed = false, saved_at = os::millis(); ask([t = pr.text()] { write_progress(t); }); }
    // what the reader has brought
    void take()
    {
        const uint32_t n = s->news;
        if (n == seen) return;
        seen = n;
        std::shared_ptr<const Lesson> l;
        int result = 0;
        std::string name;
        {
            std::lock_guard<std::mutex> lk(s->mx);
            if (state != Shared::HERE && s->state == Shared::HERE) {
                books = s->books, pages = s->pages, built = s->built, fields = s->fields;
                if (!pr_here) pr_here = true, pr_ok = s->progress_read, pr.read(s->progress);
                if (pr.last >= books) pr.last = -1;
            }
            state = s->state;
            best = s->best, best_done = s->best_done, mine = s->mine;
            // the keys go to what has come, not to the arrow they waited on
            if (s->list && s->list->id == subject_id) { if (!list && page == SUBJECT) ui.unfocus(); list = s->list; }
            if (s->book && s->book->b.id == course_id) { if (!book && page == COURSE) ui.unfocus(), name = s->book->b.title; book = s->book; }
            if (s->lesson_n == s->lesson_want && (s->lesson || s->lesson_result)) l = std::move(s->lesson), result = s->lesson_result, lesson_book = s->lesson_book ? s->lesson_book : lesson_book, s->lesson = nullptr, s->lesson_result = 0;
        }
        if (!name.empty()) title(name);
        if (state == Shared::HERE && !mine) find_mine();
        if (l) {
            const uint32_t at = opening.on ? opening.at : place();
            const bool fresh = opening.on;
            if (fresh && opening.push) remember();
            lesson = l, setting.page = -1, sheet.forget();
            if (fresh) {
                opening.on = false, mark = -1, page = READ, ui.focus("page");
                s->shelf.forget_wanted();
                started();
            }
            go_to(at);
        } else if (result) {
            if (opening.on) toast(result == Lesson::TOO_BIG ? "Not enough memory for that lesson: close an app" : "That lesson isn't on this card", I_WARNING);
            opening.on = false, setting.page = -1;
        }
    }

    // ---------------------------------------------------------------- how far you are
    int chapter() const { return lesson ? lesson->ref.chapter : -1; }
    int lessons() const { return lesson_book && lesson && lesson_book->b.id == lesson->ref.book ? (int)lesson_book->ch.size() : 0; }
    void started()   // a lesson was opened
    {
        title(lesson_book ? lesson_book->b.title : "Academy");
        if (chapter() < 0) return;
        Prog &p = pr.of[lesson->ref.book];
        p.chapter = chapter(), p.place = opening.at, p.seen = ++pr.clock;
        pr.last = lesson->ref.book, pr_changed = true;
        mine = nullptr;
        save_progress(), find_mine();
    }
    void keep_place()
    {
        if (page != READ || chapter() < 0) return;
        auto it = pr.of.find(lesson->ref.book);
        const uint32_t at = place();
        if (it == pr.of.end() || it->second.chapter != chapter() || it->second.place == at) return;
        it->second.place = at, pr_changed = true;
    }
    void find_mine()   // the names of the courses begun, the last one first
    {
        std::vector<std::pair<uint32_t, int>> v;
        for (auto &p : pr.of) if (p.first < books) v.push_back({p.second.seen, p.first});
        std::sort(v.rbegin(), v.rend());
        auto sh = s;
        mine = std::make_shared<const std::vector<Brief>>();
        ask([sh, v] {
            std::vector<Brief> b;
            for (auto &i : v) { Brief q; if (sh->pack.brief(i.second, &q)) b.push_back(q); if (b.size() > 60) break; }
            { std::lock_guard<std::mutex> lk(sh->mx); sh->mine = std::make_shared<const std::vector<Brief>>(std::move(b)); }
            sh->told();
        });
    }
    void set_done(int bk, int ch, bool on) { pr.of[bk].set(ch, on), pr_changed = true, save_progress(); }

    // ---------------------------------------------------------------- going about
    Place here()
    {
        Place p;
        p.v = page;
        switch (page) {
            case SUBJECT: p.id = subject_id, p.ls = ls_subject; break;
            case COURSE: p.id = course_id, p.ls = ls_course; break;
            case READ: p.id = lesson ? lesson->page : -1, p.at = place(); break;
            case SEARCH: p.ls = ls_found; break;
            default: break;
        }
        return p;
    }
    void remember() { keep_place(); if (page != CONTENTS && page != PICTURE) before.push_back(here()); if (before.size() > 40) before.erase(before.begin()); }
    void go_back()
    {
        opening.on = false, s->lesson_want++;
        keep_place(), save_progress();
        if (before.empty()) { page = HOME, ui.unfocus(), title("Academy"); return; }
        const Place p = before.back();
        before.pop_back();
        page = p.v, ui.unfocus();
        if (p.v == SUBJECT) open_subject(p.id, false), ls_subject = p.ls;
        else if (p.v == COURSE) open_course(p.id, false), ls_course = p.ls;
        else if (p.v == READ) { page = lesson ? READ : HOME; open_lesson(p.id, p.at, false); }
        else if (p.v == SEARCH) ls_found = p.ls, ui.focus("found");
        if (page == HOME || page == SEARCH) title("Academy");
    }
    void open_subject(int id, bool push = true)
    {
        if (push) remember();
        page = SUBJECT, ls_subject = ListState();
        if (push) ui.unfocus();
        title("Academy");
        if (list && list->id == id && list->whole) { subject_id = id; return; }
        subject_id = id, list = nullptr;
        auto sh = s;
        const uint32_t n = ++s->list_want;
        ask([sh, id, n] {
            Listing l;
            Subject t, q;
            if (!sh->pack.subject(id, &t)) return;
            l.id = id, l.name = t.name, l.total = t.total;
            for (int k : t.subs) if (sh->pack.subject(k, &q) && q.total) q.subs.clear(), q.books.clear(), l.subs.push_back(q);
            for (size_t i = 0; i <= t.books.size(); i++) {
                if (sh->list_want != n) return;
                l.whole = i == t.books.size();
                if (i % 20 == 8 || l.whole) { { std::lock_guard<std::mutex> lk(sh->mx); sh->list = std::make_shared<const Listing>(l); } sh->told(); }
                Brief b;
                if (!l.whole && sh->pack.brief(t.books[i], &b)) l.books.push_back(b);
            }
        });
    }
    void open_course(int id, bool push = true)
    {
        if (push) remember();
        page = COURSE, ls_course = ListState(), course_id = id;
        if (push) ui.unfocus();
        if (book && book->b.id == id) { title(book->b.title); return; }
        book = nullptr;
        if (lesson_book && lesson_book->b.id == id) { book = lesson_book; title(book->b.title); return; }
        auto sh = s;
        const uint32_t n = ++s->book_want;
        ask([sh, id, n] {
            if (sh->book_want != n) return;
            auto b = std::make_shared<Book>();
            if (!sh->pack.book(id, b.get())) b->b.id = id, b->b.title = "It can't be read";
            { std::lock_guard<std::mutex> lk(sh->mx); sh->book = b; }
            sh->told();
        });
    }
    void open_lesson(int id, uint32_t at = 0, bool push = true)
    {
        opening.on = true, opening.page = id, opening.at = at, opening.push = push, opening.t0 = os::millis();
        auto sh = s;
        const uint32_t n = ++s->lesson_want;
        const int w = ui.w, z = size;
        ask([sh, id, n, w, z] {
            const auto stop = [&] { return sh->lesson_want != n || sh->quit; };
            if (stop()) return;
            auto l = std::make_shared<Lesson>();
            std::shared_ptr<const Book> bk;
            PageRef r;
            int e = Lesson::GONE;
            if (sh->pack.page(id, &r)) {
                { std::lock_guard<std::mutex> lk(sh->mx); if (sh->lesson_book && sh->lesson_book->b.id == r.book) bk = sh->lesson_book; else if (sh->book && sh->book->b.id == r.book) bk = sh->book; }
                if (!bk) { auto b = std::make_shared<Book>(); if (sh->pack.book(r.book, b.get())) bk = b; }
                std::string top;
                if (bk && r.chapter >= 0 && r.chapter < (int)bk->ch.size()) top = cp1252(bk->b.title) + os::format(" \x95 lesson %d of %d", r.chapter + 1, (int)bk->ch.size());
                else if (bk) top = cp1252(bk->b.title);
                e = l->load(sh->pack, id, w, z, top, stop);
            }
            if (stop()) return;
            { std::lock_guard<std::mutex> lk(sh->mx); sh->lesson = e ? nullptr : l, sh->lesson_result = e, sh->lesson_n = n; if (bk) sh->lesson_book = bk; }
            sh->told();
        });
    }
    void set_again()   // the window or the size of the text changed
    {
        if (!lesson || opening.on || (lesson->width == ui.w && lesson->size == size) || (setting.page == lesson->page && setting.w == ui.w && setting.size == size) || ui.w < 100) return;
        setting.page = lesson->page, setting.w = ui.w, setting.size = size;
        auto sh = s;
        const uint32_t n = ++s->lesson_want;
        ask([sh, o = lesson, n, w = ui.w, z = size] {
            const auto stop = [&] { return sh->lesson_want != n || sh->quit; };
            auto l = std::make_shared<Lesson>();
            const int e = l->again(*o, w, z, stop);
            if (stop()) return;
            { std::lock_guard<std::mutex> lk(sh->mx); sh->lesson = e ? nullptr : l, sh->lesson_result = e, sh->lesson_n = n; }
            sh->told();
        });
    }
    void open_chapter(const Book &b, int i, bool push = true)   // the one you were in: where you were
    {
        const auto it = pr.of.find(b.b.id);
        if (i >= 0 && i < (int)b.ch.size()) open_lesson((int)b.ch[(size_t)i].page, it != pr.of.end() && it->second.chapter == i ? it->second.place : 0, push);
    }
    void carry_on(const Book &b)
    {
        const auto it = pr.of.find(b.b.id);
        if (it == pr.of.end()) { open_chapter(b, 0); return; }
        const int c = std::min(it->second.chapter, (int)b.ch.size() - 1);
        if (c >= 0) open_lesson((int)b.ch[(size_t)c].page, it->second.place);
    }
    void carry_on(int id)   // from the first page: its lessons aren't known yet
    {
        if (lesson_book && lesson_book->b.id == id) { carry_on(*lesson_book); return; }
        if (book && book->b.id == id) { carry_on(*book); return; }
        open_course(id);
        go_on = id;
    }
    int go_on = -1;
    void next_lesson(int d)
    {
        if (!lesson || opening.on) return;
        const int c = chapter(), n = lessons();
        if (c < 0 || !n) { toast("This page isn't one of the course's lessons", I_BOOK); return; }
        if (d > 0) set_done(lesson->ref.book, c, true);
        if (c + d >= 0 && c + d < n) { open_chapter(*lesson_book, c + d, false); return; }
        if (d < 0) { toast("This is the first lesson", I_BOOK); return; }
        const int left = n - pr.of[lesson->ref.book].count();
        toast(left > 0 ? "That was the last lesson. " + many(left, "lesson") + " not read yet" : "You've finished the course. Well done!", I_ACADEMY);
        const int id = lesson->ref.book;
        if (!before.empty() && before.back().v == COURSE && before.back().id == id) go_back();
        else open_course(id, false), ui.unfocus();
    }

    // ---------------------------------------------------------------- finding
    void open_search(const std::string &t) { if (page != SEARCH) remember(); page = SEARCH, typed = t, ls_found = ListState(); ui.focus("q"); title("Academy"); if (!t.empty()) search(); ui.dirty = true; }
    void search()
    {
        auto sh = s;
        const uint32_t n = ++s->find_want;
        ask([sh, n, q = typed] {
            const auto stop = [&] { return sh->find_want != n; };
            if (stop()) return;
            const auto name = [&](Hit &t) {
                Brief b;
                PageRef r;
                if (t.course) { if (sh->pack.brief(t.id, &b)) t.title = b.title, t.in = many(b.lessons, "lesson"), t.rank = b.field; }
                else { t.title = sh->pack.page_title(t.id); if (sh->pack.page(t.id, &r) && sh->pack.brief(r.book, &b)) t.in = b.title, t.rank = b.field; }
            };
            const auto show = [&](const std::vector<Hit> &v, size_t n) { { std::lock_guard<std::mutex> lk(sh->mx); sh->hits.assign(v.begin(), v.begin() + (long)n), sh->hits_for = q; } sh->told(); };
            const std::string key = search_key(cp1252(q));
            std::vector<Hit> h = sh->pack.search(key, 40, stop);
            if (stop()) return;
            for (size_t i = 0; i < h.size(); i++) { if (stop()) return; name(h[i]); if (i == 6 || i + 1 == h.size()) show(h, i + 1); }
            if (!h.empty()) return;
            // not one title goes like that: the longest word, and the others anywhere in the title or the course's
            std::vector<std::string> w;
            for (size_t a = 0; a < key.size();) { const size_t e = std::min(key.find(' ', a), key.size()); w.push_back(key.substr(a, e - a)); a = e + 1; }
            if (w.size() > 1) {
                std::vector<Hit> some = sh->pack.search(*std::max_element(w.begin(), w.end(), [](auto &a, auto &b) { return a.size() < b.size(); }), 150, stop);
                for (auto &t : some) {
                    if (stop()) return;
                    name(t);
                    const std::string all = " " + search_key(cp1252(t.title + " " + t.in));
                    if (std::all_of(w.begin(), w.end(), [&](auto &x) { return all.find(" " + x) != std::string::npos; })) { h.push_back(t); if (h.size() == 6) show(h, 6); }
                    if (h.size() == 40) break;
                }
            }
            show(h, h.size());
        });
    }

    // ---------------------------------------------------------------- the lesson's place in the window
    uint32_t place() const   // the byte at the top
    {
        if (!lesson || !lesson->n) return 0;
        const Block &b = lesson->b[lesson->at_y((int)rd.off + 4)];
        return rd.off < 20 || b.off >= lesson->bytes ? 0 : b.off;
    }
    void go_to(uint32_t at) { rd.off = at && lesson ? (float)lesson->b[lesson->at_byte(at)].y : 0, rd.vel = 0, glide = 0, bar_off = 0, was_off = rd.off; }
    int whole() const { return lesson ? BAR + lesson->height + TAIL : 0; }
    int section() const   // which one is being read, -1 before the first
    {
        int k = -1;
        if (lesson) for (size_t i = 0; i < lesson->heads.size() && (float)lesson->b[lesson->heads[i]].y <= rd.off + 30; i++) k = (int)i;
        return k;
    }
    bool night() const { return paper ? paper == 2 : th.dark; }
    void toggle_night() { paper = night() ? 1 : 2; cfg::set("academy.paper", paper); ui.dirty = true; }
    void resize(int d) { const int z = std::max(0, std::min(2, size + d)); if (z == size) return; size = z; cfg::set("academy.text", z); ui.dirty = true; }

    int period() override { return 500; }
    bool event(Event &e) override
    {
        if (e.t == Event::KEY || e.t == Event::DOWN || e.t == Event::MOVE) touched = os::millis();
        if (e.t == Event::BLUR) keep_place(), save_progress();
        return false;
    }
    bool tick() override
    {
        const uint32_t now = os::millis();
        // a page takes a while to read: the screens stay on for four minutes after the last touch
        if (page == READ && focused() && now - touched < 240000) hold_saver();
        if (page == READ && now - saved_at > 60000) keep_place(), save_progress();
        if (state == Shared::NONE && ++tries % 6 == 0) look();
        return opening.on && now - opening.t0 < 1500;
    }
    int tries = 0;

    // ---------------------------------------------------------------- the window
    void view() override
    {
        take();
        if (go_on >= 0 && book && book->b.id == go_on) { go_on = -1; if (!before.empty() && page == COURSE) { page = before.back().v, before.pop_back(); carry_on(*book); } }
        if (state != Shared::HERE) { nothing(); return; }
        set_again();
        switch (page) {
            case HOME: page_home(ui.body()); break;
            case SUBJECT: page_subject(ui.body()); break;
            case COURSE: page_course(ui.body()); break;
            case READ: if (lesson) page_read(ui.body()); else page = HOME; break;
            case CONTENTS: page_contents(ui.body()); break;
            case SEARCH: page_search(ui.body()); break;
            case SETUP: page_setup(ui.body()); break;
            case PICTURE: page_picture(ui.body()); break;
        }
        if (opening.on && page != READ && ui.drawing && os::millis() - opening.t0 > 350) {   // reading a long one takes a moment
            const Rect r = {ui.w / 2 - 48, ui.h - 40, 96, 28};
            ui.g.shadow(r, 8, 6), ui.g.round(r, 8, th.card), ui.g.text_in(r, "Opening", F12B, th.text, CENTER);
        }
    }
    bool head(Rect &r, const std::string &t, int spare = 0)   // true: back
    {
        Rect b = r.top(BAR);
        if (ui.drawing) { ui.g.fill(b, th.panel); ui.g.hline(0, b.b() - 1, ui.w, th.line); ui.g.text_in({44, b.y, ui.w - 52 - spare, b.h}, t, F12B, th.text); }
        return ui.icon_button(b.left(38), I_LEFT, "back") || ui.back();
    }
    void nothing()
    {
        if (ui.button({ui.w / 2 - 60, ui.h - 46, 120, 34}, "Look again", I_REFRESH)) look();
        if (!ui.drawing) return;
        ui.g.tile({ui.w / 2 - 22, 20, 44, 44}, I_ACADEMY, OURS);
        const bool looked = state == Shared::NONE;
        ui.g.text_in({0, 72, ui.w, 22}, looked ? "No courses on the card" : "Looking on the card", F16, th.text, CENTER);
        if (looked) ui.g.wrap({26, 98, ui.w - 52, 60}, "Copy the academy folder from the computer to the top of the SD card, with the card in the computer.", F10, th.dim);
    }
    void meter(Rect r, int part, int all, Color c)
    {
        ui.g.round(r, r.h / 2, th.press);
        if (all > 0 && part > 0) ui.g.round({r.x, r.y, std::max(r.h, r.w * std::min(part, all) / all), r.h}, r.h / 2, c);
    }
    std::string field_name(int f) const { for (auto &q : fields) if (q.id == f) return q.name; return ""; }
    void course_row(const Brief &b, Rect r, bool sel, bool where)   // where: which subject it's from
    {
        const FieldLook l = field_look(field_name(b.field));
        const auto it = pr.of.find(b.id);
        std::string sub = many(b.lessons, "lesson");
        if (*status_name(b.status)) sub = std::string(status_name(b.status)) + " \xE2\x80\xA2 " + sub;
        if (where && b.field >= 0) sub += " \xE2\x80\xA2 " + field_name(b.field);
        ui.row(r, sel, l.icon, b.title, sub, "", 0, l.color);
        if (it != pr.of.end() && it->second.count()) meter({r.x + 44, r.b() - 5, 60, 3}, it->second.count(), b.lessons, th.good);
    }
    void section_title(Rect r, const char *t) { ui.g.text(r.x + 14, r.b() - F10.h - 4, t, F10, th.accent, r.w - 28); }

    // ---- the first page
    struct Item { enum T : uint8_t { FIND, NAME, RESUME, COURSE_, SOME } t; const char *text; const Brief *b; };
    void page_home(Rect r)
    {
        Rect top = r.top(BAR);
        if (ui.drawing) ui.g.fill(top, th.panel);
        if (ui.icon_button(top.right(36), I_SETTINGS, "setup")) { remember(), page = SETUP, ui.unfocus(); return; }
        if (ui.icon_button(top.right(36), I_SEARCH, "find")) { open_search(""); return; }
        ui.tabs(top, {"Learn", "Subjects", "Finished"}, &tab);
        if (ui.drawing) ui.g.hline(0, BAR - 1, ui.w, th.line);
        typing_searches();
        if (tab == 1) {
            ui.first("fields");
            const int k = ui.list("fields", r, (int)fields.size(), 40, ls_fields, [&](int i, Rect q, bool sel) {
                const Subject &f = fields[(size_t)i];
                const FieldLook l = field_look(f.name);
                ui.row(q, sel, l.icon, f.name, "", many(f.total, "course"), 0, l.color);
            });
            if (k >= 0) subject_name = fields[(size_t)k].name, open_subject(fields[(size_t)k].id);
            return;
        }
        if (tab == 2) {
            ui.first("best");
            if (best_done < 100 && ui.drawing) {
                const Rect b = r.top(24);
                ui.g.text_in(b.in(14, 0), os::format("Looking through the courses: %d%%", best_done), F10, th.dim);
            } else if (best_done < 100) r.top(24);
            const int k = ui.list("best", r, best ? (int)best->size() : 0, 44, ls_best, [&](int i, Rect q, bool sel) { course_row((*best)[(size_t)i], q, sel, true); });
            if (k >= 0) open_course((*best)[(size_t)k].id);
            return;
        }
        std::vector<Item> v = {{Item::FIND, "", nullptr}};
        const bool begun = mine && !mine->empty();
        if (begun) {
            v.push_back({Item::NAME, "Carry on", nullptr}), v.push_back({Item::RESUME, "", &(*mine)[0]});
            if (mine->size() > 1) v.push_back({Item::NAME, "Your courses", nullptr});
            for (size_t i = 1; i < mine->size(); i++) v.push_back({Item::COURSE_, "", &(*mine)[i]});
        }
        if (best && !best->empty() && (!begun || mine->size() < 4)) {
            v.push_back({Item::NAME, "Good ones to begin with", nullptr});
            // a few of the finished ones, others tomorrow
            const size_t n = best->size(), day = (size_t)(time(nullptr) / 86400);
            for (size_t i = 0; i < std::min<size_t>(6, n); i++) v.push_back({Item::COURSE_, "", &(*best)[(day * 7 + i * (n / std::min<size_t>(6, n))) % n]});
        }
        ui.first("learn");
        const int k = ui.flow("learn", r, (int)v.size(), [&](int i, bool *pick) { const auto t = v[(size_t)i].t; *pick = t != Item::NAME; return t == Item::FIND ? 46 : t == Item::NAME ? 24 : t == Item::RESUME ? 70 : 44; }, ls_learn, [&](int i, Rect q, bool sel) {
            const Item &it = v[(size_t)i];
            if (it.t == Item::NAME) section_title(q, it.text);
            else if (it.t == Item::COURSE_) course_row(*it.b, q, sel, true);
            else if (it.t == Item::FIND) {
                const Rect b = {q.x + 10, q.y + 8, q.w - 20, 34};
                ui.g.round(b, RAD, sel ? th.sel : th.card);
                ui.g.icon(b.x + 10, b.cy() - 8, I_SEARCH, sel ? th.accent : th.dim);
                ui.g.text_in({b.x + 34, b.y, b.w - 40, b.h}, "Search " + many(books, "course") + ", " + many(pages, "lesson"), F12, th.dim);
            } else {
                const Brief &b = *it.b;
                const FieldLook l = field_look(field_name(b.field));
                const Prog &p = pr.of[b.id];
                const Rect c = {q.x + 10, q.y + 2, q.w - 20, q.h - 6};
                ui.g.round(c, RAD + 2, sel ? th.sel : th.card);
                ui.g.tile({c.x + 10, c.y + 11, 42, 42}, l.icon, l.color);
                ui.g.text(c.x + 62, c.y + 8, b.title, F12B, th.text, c.w - 98);
                ui.g.text(c.x + 62, c.y + 26, os::format("Lesson %d of %d", std::min(p.chapter + 1, b.lessons), b.lessons), F10, th.dim, c.w - 98);
                meter({c.x + 62, c.b() - 16, c.w - 104, 4}, p.count(), b.lessons, th.good);
                ui.g.icon(c.r() - 28, c.cy() - 8, I_PLAY, th.accent);
            }
        });
        if (k < 0) return;
        const Item it = v[(size_t)k];
        if (it.t == Item::FIND) open_search("");
        else if (it.t == Item::RESUME) carry_on(it.b->id);
        else if (it.b) open_course(it.b->id);
    }
    void typing_searches()
    {
        if (ui.ev.t == Event::KEY && ui.ev.key.ch && isalnum((uint8_t)ui.ev.key.ch) && !(ui.ev.key.mods & (M_CTRL | M_ALT | M_OPT)) && !ui.modal()) { const char c = ui.ev.key.ch; ui.ev.t = Event::NONE; open_search(std::string(1, c)); }
    }

    // ---- a subject
    void page_subject(Rect r)
    {
        if (head(r, list ? list->name : subject_name)) { go_back(); return; }
        typing_searches();
        if (page != SUBJECT) return;
        if (!list) { if (ui.drawing) ui.g.text_in({0, r.y + 40, ui.w, 20}, "Looking", F12, th.dim, CENTER); return; }
        const int ns = (int)list->subs.size(), nb = (int)list->books.size(), t1 = ns ? 1 : 0, t2 = nb ? 1 : 0;
        ui.first("subject");
        const int k = ui.flow("subject", r, t1 + ns + t2 + nb, [&](int i, bool *pick) { const bool name = (t1 && !i) || (t2 && i == t1 + ns); *pick = !name; return name ? 24 : i < t1 + ns ? 36 : 44; }, ls_subject, [&](int i, Rect q, bool sel) {
            if (t1 && !i) section_title(q, "Subjects");
            else if (i < t1 + ns) { const Subject &f = list->subs[(size_t)(i - t1)]; ui.row(q, sel, I_BOOK, f.name, "", many(f.total, "course")); }
            else if (t2 && i == t1 + ns) section_title(q, "Courses");
            else course_row(list->books[(size_t)(i - t1 - ns - t2)], q, sel, false);
        });
        if (k < 0) return;
        if (k < t1 + ns) { const Subject f = list->subs[(size_t)(k - t1)]; subject_name = f.name; open_subject(f.id); }
        else open_course(list->books[(size_t)(k - t1 - ns - t2)].id);
    }

    // ---- a course: what it is, how far you are, its lessons
    int lesson_menu = -1;
    void page_course(Rect r)
    {
        if (head(r, book ? field_name(book->b.field) : "")) { go_on = -1; go_back(); return; }
        if (!book) { if (ui.drawing) ui.g.text_in({0, r.y + 40, ui.w, 20}, "Looking", F12, th.dim, CENTER); return; }
        const Book &b = *book;
        const auto it = pr.of.find(b.b.id);
        const Prog *p = it == pr.of.end() ? nullptr : &it->second;
        const int n = (int)b.ch.size(), done = p ? p->count() : 0;
        const std::string about = b.about.size() > 420 ? b.about.substr(0, b.about.rfind(' ', 420)) + "..." : b.about;
        const Rect in = {14, 0, ui.w - 28, 4000};
        const int th1 = ui.g.wrap({0, 0, in.w - 52, 4000}, b.b.title, F16, 0, false), thd = std::max(th1 + 18, 46), ab = about.empty() ? 0 : ui.g.wrap(in, about, F12, 0, false) + 16, top = 10 + thd + 6 + (done ? 20 : 0);
        ui.first("course");
        int held = -1;
        const int k = ui.flow("course", r, n + 3, [&](int i, bool *pick) { *pick = i == 1 || i > 2; return !i ? top : i == 1 ? 44 : i == 2 ? ab + 24 : 34; }, ls_course, [&](int i, Rect q, bool sel) {
            if (!i) {
                const FieldLook l = field_look(field_name(b.b.field));
                int y = q.y + 10;
                ui.g.tile({in.x, y + 1, 42, 42}, l.icon, l.color);
                ui.g.wrap({in.x + 52, y, in.w - 52, 400}, b.b.title, F16, th.text);
                ui.g.text(in.x + 52, y + th1 + 1, (*status_name(b.b.status) ? std::string(status_name(b.b.status)) + " \xE2\x80\xA2 " : std::string()) + many(n, "lesson") + (b.b.junior ? " \xE2\x80\xA2 for children" : ""), F10, th.dim, in.w - 52);
                y += thd + 6;
                if (done) { ui.g.text(in.x, y, os::format("%d of %d read", done, n), F10, th.dim); meter({in.x + 84, y + 5, in.w - 84, 4}, done, n, th.good); }
            } else if (i == 1) {
                const Rect c = {q.x + 10, q.y + 3, q.w - 20, 36};
                ui.g.round(c, RAD, sel ? th.accent : th.sel);
                ui.g.text_in(c.in(10, 0), !n ? "It has no lessons" : p ? os::format("Carry on with lesson %d", std::min(p->chapter, n - 1) + 1) : "Begin", F12B, sel ? th.on_accent : th.accent, CENTER);
            } else if (i == 2) { if (ab) ui.g.wrap({in.x, q.y + 8, in.w, 4000}, about, F12, th.text); section_title(q, "Lessons"); }
            else lesson_row(b, i - 3, q, sel, p && p->chapter == i - 3);
        }, &held);
        if (held > 2) { lesson_menu = held - 3; const bool is = p && p->is_done(lesson_menu); ui.open_menu("lesson", b.lesson(lesson_menu), {"Open", is ? "Not read yet" : "I know this one"}, {I_BOOK, is ? I_CLOSE : I_CHECK}); }
        int m;
        if (ui.picked("lesson", &m)) { if (!m) open_chapter(b, lesson_menu); else set_done(b.b.id, lesson_menu, !(p && p->is_done(lesson_menu))), mine = nullptr, find_mine(); return; }
        if (k == 1 && n) carry_on(b);
        else if (k > 2) open_chapter(b, k - 3);
    }
    void lesson_row(const Book &b, int i, Rect q, bool sel, bool here)
    {
        const auto it = pr.of.find(b.b.id);
        const bool done = it != pr.of.end() && it->second.is_done(i);
        if (sel) ui.g.round(q.in(4, 1), RAD, th.sel);
        if (done) ui.g.icon(q.x + 13, q.cy() - 8, I_CHECK, th.good);
        else ui.g.text_in({q.x + 8, q.y, 26, q.h}, std::to_string(i + 1), F10, here ? th.accent : th.faint, CENTER);
        const int in = 40 + std::min<int>(3, b.ch[(size_t)i].level) * 12;
        ui.g.text_in({q.x + in, q.y, q.w - in - 12, q.h}, b.lesson(i), here ? F12B : F12, done && !sel ? th.dim : th.text);
    }

    // ---- reading
    void page_read(Rect r)
    {
        const int all = whole();
        const Theme pt = night() == th.dark ? th : theme_as(night());
        const Look k = {pt.bg, pt.text, pt.dim, pt.accent, pt.sel, pt.card, pt.line, pt.dark};
        const float most = (float)std::max(0, all - r.h);
        const auto by = [&](float d) { glide = std::max(-rd.off, std::min(most - rd.off, glide + d)); rd.vel = 0; ui.anim = true; };
        if (ui.ev.t == Event::UP || ui.ev.t == Event::DOWN) tap_x = ui.ev.x, tap_y = ui.ev.y;
        if (ui.ev.t == Event::DOWN) glide = 0;
        ui.first("page");
        if (glide != 0) {
            if (ui.ev.t == Event::TICK) { const float d = fabsf(glide) < 3 ? glide : glide * 0.3f; rd.off += d, glide -= d; if (fabsf(glide) < 0.5f) glide = 0; }
            ui.anim = true;
        }
        ui.wheel(rd, r, all);
        // the bar goes up with the page and comes back when it's pulled down
        const float moved = rd.off - was_off;
        was_off = rd.off;
        bar_off = std::max(0.0f, std::min({(float)BAR, bar_off + moved, rd.off}));
        const int by_bar = BAR - (int)bar_off;

        const Ui::Hit h = ui.hit(ui.id("page"), r);
        const int tail = r.y + BAR + lesson->height - (int)rd.off;
        const bool end = tail < r.b(), last = chapter() >= 0 && chapter() + 1 >= lessons();
        if (h.click && tap_or_enter(r)) return;
        const float page_h = (float)(r.h - 40);
        if (ui.key(K_DOWN)) by(ui.ev.key.repeat ? 40 : 56);
        else if (ui.key(K_UP)) by(ui.ev.key.repeat ? -40 : -56);
        else if (ui.plain(' ') || ui.key(K_PGDN)) by(page_h);
        else if (ui.key(' ', M_SHIFT) || ui.key(K_PGUP)) by(-page_h);
        else if (ui.key(K_RIGHT)) choose(1, by);
        else if (ui.key(K_LEFT)) choose(-1, by);
        else if (ui.key(K_HOME)) go_to(0);
        else if (ui.key(K_END)) rd.off = most, glide = 0;
        else if (ui.plain('n')) { next_lesson(1); return; }
        else if (ui.plain('p')) { next_lesson(-1); return; }
        else if (ui.plain('c')) { open_contents(); return; }
        else if (ui.plain('=')) resize(1);
        else if (ui.plain('-')) resize(-1);
        else if (ui.plain('\\')) toggle_night();

        if (ui.drawing) {
            Gfx &g = ui.g;
            g.fill(r, k.bg);
            if (!sheet.draw(g, *lesson, r, (int)rd.off - BAR, k, s->shelf, mark)) s->cv.notify_all();
        }
        if (end) {
            const Rect b = {r.x + MARGIN, tail + 12, r.w - 2 * MARGIN, 40};
            const std::string t = chapter() < 0 || !lessons() ? "" : last ? "Finish the course" : "Next: " + lesson_book->lesson(chapter() + 1);
            if (!t.empty()) {
                const Ui::Hit q = ui.hit(ui.id("next"), b, false);
                if (q.click) { next_lesson(1); return; }
                if (ui.drawing) { ui.g.round(b, RAD, q.down ? k.link : k.sel); ui.g.text_in(b.in(12, 0), t, F12B, q.down ? pt.on_accent : k.link, CENTER); }
            }
            if (ui.drawing) ui.g.text_in({r.x + MARGIN, tail + 60, r.w - 2 * MARGIN, 14}, "From Wikibooks, by its contributors", F10, k.dim, CENTER), ui.g.text_in({r.x, tail + 74, r.w, 14}, "Creative Commons BY-SA 4.0", F10, k.dim, CENTER);
        }
        // the bar over it
        if (by_bar > 0) {
            Rect b = {r.x, r.y - (int)bar_off, r.w, BAR};
            if (ui.drawing) { ui.g.fill(b, pt.panel); ui.g.hline(b.x, b.b() - 1, b.w, pt.line); }
            const Theme was = th;
            th = pt;
            ui.limit({r.x, r.y, r.w, by_bar});
            const bool bk = ui.icon_button(b.left(38), I_LEFT, "back"), more = ui.icon_button(b.right(36), I_MORE, "more"), con = ui.icon_button(b.right(36), I_MENU, "contents");
            ui.limit(ui.body());
            if (ui.drawing) { ui.hit(1, {}, false); ui.g.text_in(b.in(6, 0), opening.on && os::millis() - opening.t0 > 350 ? "Opening" : lesson_name(), F12B, th.text); }
            th = was;
            if (bk) { go_back(); return; }
            if (con) { open_contents(); return; }
            if (more) reader_menu();
        }
        if (ui.drawing && most > 0) ui.g.fill({r.x, r.y + by_bar - (by_bar > 0 ? 2 : 0), (int)((float)r.w * std::min(1.0f, rd.off / most)), 2}, k.link);
        int m;
        if (ui.picked("reader", &m)) {
            if (m == 0) next_lesson(1);
            else if (m == 1) next_lesson(-1);
            else if (m == 2) set_done(lesson->ref.book, chapter(), !pr.of[lesson->ref.book].is_done(chapter()));
            else if (m == 3) open_course(lesson->ref.book);
            else if (m == 4) remember(), page = SETUP, ui.unfocus();
            return;
        }
        if (ui.back()) { if (mark >= 0) mark = -1; else go_back(); }
    }
    std::string lesson_name() const { return lesson ? lesson->title() : ""; }
    void reader_menu()
    {
        const bool done = chapter() >= 0 && pr.of[lesson->ref.book].is_done(chapter());
        ui.open_menu("reader", lesson_name(), {"Next lesson", "The one before", done ? "Not read yet" : "I've read this", "The course", "Text and paper"}, {I_RIGHT, I_LEFT, done ? I_CLOSE : I_CHECK, I_BOOK, I_TEXT});
    }
    bool tap_or_enter(Rect r)   // true: it went somewhere
    {
        if (ui.keys) { if (mark >= 0) return follow(mark); if (rd.off >= (float)(whole() - r.h) - 2) { next_lesson(1); return true; } glide = (float)(r.h - 40), ui.anim = true; return false; }
        const Page::Spot *best = nullptr;
        int near = 9;
        for (auto &q : sheet.spots) {
            const int dx = std::max({q.r.x - tap_x, tap_x - q.r.r(), 0}), dy = std::max({q.r.y - tap_y, tap_y - q.r.b(), 0}), d = std::max(dx, dy);
            if (d < near || (d == near && q.link >= 0)) near = d, best = &q;
        }
        if (best && best->link >= 0) return follow(best->link);
        if (best && !near && best->pic >= 0) {
            const Picture &p = lesson->pics[(size_t)best->pic];
            if (p.ref.w * 10 > p.w * 11) { big = p, big.w = p.ref.w, big.h = p.ref.h, big.depth = 0, big.small = false, px = py = 0, page = PICTURE; return true; }
        }
        bar_off = bar_off > 0 ? 0 : std::min((float)BAR, rd.off);   // anywhere else: the bar comes or goes
        was_off = rd.off;
        return false;
    }
    bool follow(int link)
    {
        const uint32_t to = lesson->links[(size_t)link].page;
        mark = link;
        if ((int)to >= pages) { toast("That page isn't on this card", I_BOOK); return false; }
        open_lesson((int)to);
        return true;
    }
    template <class F> void choose(int d, F by)   // the next link on the screen; none: on to where there may be one
    {
        const auto &v = sheet.shown;
        if (v.empty()) { mark = -1, by((float)(d * (ui.h - 40))); return; }
        const auto it = std::find(v.begin(), v.end(), mark);
        if (it == v.end()) mark = d > 0 ? v.front() : v.back();
        else if (d > 0 && it + 1 != v.end()) mark = it[1];
        else if (d < 0 && it != v.begin()) mark = it[-1];
        else by((float)(d * (ui.h - 60)));
    }

    // ---- a picture bigger than the page: moved about
    void page_picture(Rect r)
    {
        const float mx = (float)std::max(0, (int)big.w + 24 - r.w), my = (float)std::max(0, (int)big.h + 24 - r.h);
        if (ui.ev.t == Event::DOWN) panning = true, fx = ui.ev.x, fy = ui.ev.y;
        else if (ui.ev.t == Event::MOVE && panning) px += (float)(fx - ui.ev.x), py += (float)(fy - ui.ev.y), fx = ui.ev.x, fy = ui.ev.y;
        else if (ui.ev.t == Event::UP) panning = false;
        if (ui.key(K_LEFT)) px -= 40;
        if (ui.key(K_RIGHT)) px += 40;
        if (ui.key(K_UP)) py -= 40;
        if (ui.key(K_DOWN)) py += 40;
        px = std::max(0.0f, std::min(mx, px)), py = std::max(0.0f, std::min(my, py));
        if (ui.hit(ui.id("picture"), r, true, true).click || ui.back()) { page = READ, ui.focus("page"); return; }
        if (!ui.drawing) return;
        const Theme pt = night() == th.dark ? th : theme_as(night());
        ui.g.fill(r, pt.bg);
        const int x = mx > 0 ? 12 - (int)px : (r.w - big.w) / 2, y = my > 0 ? 12 - (int)py : (r.h - big.h) / 2;
        if (const ImageP m = s->shelf.get(big)) draw_image(ui.g, x, y, *m, pt.text, pt.dark);
        else s->cv.notify_all(), ui.g.text_in(r, "Opening", F12, pt.dim, CENTER);
        if (mx > 0) { const int w = r.w * r.w / (big.w + 24); ui.g.round({(int)(px * (float)(r.w - w) / mx), r.b() - 4, w, 2}, 1, pt.faint); }
    }

    // ---- what's in the lesson, and in the course
    void open_contents() { page = CONTENTS, ctab = lesson->heads.empty() ? 1 : 0; ls_heads = ls_lessons = ListState(); ls_heads.sel = std::max(0, section()), ls_lessons.sel = std::max(0, chapter()); ui.unfocus(); }
    void page_contents(Rect r)
    {
        if (!lesson) { page = HOME; return; }
        Rect top = r.top(BAR);
        const bool bk = ui.icon_button(top.left(38), I_LEFT, "back");
        ui.tabs(top, {"This lesson", "The course"}, &ctab);
        if (ui.drawing) ui.g.fill({0, 0, 38, BAR}, th.panel), ui.g.hline(0, BAR - 1, ui.w, th.line);
        if (ui.drawing) ui.icon_button({0, 0, 38, BAR}, I_LEFT, "back");
        if (bk || ui.back() || ui.plain('c')) { page = READ, ui.focus("page"); return; }
        if (!ctab) {
            const int n = (int)lesson->heads.size() + 1, now = section();
            ui.first("heads");
            const int k = ui.list("heads", r, n, 32, ls_heads, [&](int i, Rect q, bool sel) {
                if (sel) ui.g.round(q.in(4, 1), RAD, th.sel);
                const Block *b = i ? &lesson->b[lesson->heads[(size_t)i - 1]] : nullptr;
                const int in = 16 + (b ? (b->level - 2) * 12 : 0);
                if (i - 1 == now) ui.g.round({q.x + 7, q.cy() - 7, 3, 14}, 1, th.accent);
                ui.g.text_in({q.x + in, q.y, q.w - in - 12, q.h}, b ? lesson->plain(lesson->heads[(size_t)i - 1]) : "The beginning", !b || b->level == 2 ? F12B : F12, i - 1 == now ? th.accent : th.text);
            });
            if (k >= 0) { page = READ, ui.focus("page"); go_to(0); if (k) rd.off = std::min((float)std::max(0, whole() - ui.h), (float)lesson->b[lesson->heads[(size_t)k - 1]].y), was_off = rd.off; }
            return;
        }
        if (!lessons()) { if (ui.drawing) ui.g.text_in({0, r.y + 40, ui.w, 20}, "This page isn't in a course", F12, th.dim, CENTER); return; }
        ui.first("lessons");
        const int k = ui.list("lessons", r, lessons(), 34, ls_lessons, [&](int i, Rect q, bool sel) { lesson_row(*lesson_book, i, q, sel, i == chapter()); });
        if (k == chapter()) page = READ, ui.focus("page");
        else if (k >= 0) page = READ, open_chapter(*lesson_book, k, false);
    }

    // ---- finding
    void page_search(Rect r)
    {
        Rect b = r.top(38);
        if (ui.drawing) { ui.g.fill(b, th.panel); ui.g.hline(0, b.b() - 1, ui.w, th.line); }
        ui.first("q");
        if (ui.icon_button(b.left(38), I_LEFT, "back") || ui.key(K_ESC) || (ui.ev.t == Event::KEY && typed.empty() && ui.key(K_BKSP))) { s->find_want++; go_back(); return; }
        if (!typed.empty() && ui.icon_button({b.r() - 34, b.y + 3, 30, 32}, I_CLOSE, "clear")) typed.clear(), ui.focus("q");
        if (ui.field({b.x, b.y + 4, b.w - (typed.empty() ? 8 : 38), 30}, "q", &typed, "A course or a lesson")) { ls_found = ListState(); if (!typed.empty()) search(); }
        const bool enter = ui.submitted;
        std::vector<Hit> v;
        bool fresh;
        { std::lock_guard<std::mutex> lk(s->mx); fresh = s->hits_for == typed; if (!typed.empty()) v = s->hits; }
        const int k = ui.list("found", r, (int)v.size(), 40, ls_found, [&](int i, Rect q, bool sel) {
            const Hit &t = v[(size_t)i];
            const FieldLook l = field_look(field_name(t.rank));
            if (t.course) ui.row(q, sel, l.icon, t.title, t.in, "", 0, l.color);
            else ui.row(q, sel, I_TEXT, t.title, t.in, "");
        });
        if (v.empty() && ui.drawing) ui.g.text_in({0, r.y + 34, ui.w, 20}, typed.empty() ? "Anything you'd like to learn" : fresh ? "Nothing here is called that" : "Looking", F12, th.dim, CENTER);
        const int go = k >= 0 ? k : enter && fresh && !v.empty() ? 0 : -1;
        if (go < 0) return;
        if (v[(size_t)go].course) open_course(v[(size_t)go].id); else open_lesson(v[(size_t)go].id);
    }

    // ---- text, paper, what this is
    void page_setup(Rect r)
    {
        if (head(r, "Academy")) { go_back(); return; }
        Ui::Form f;
        ui.form_begin(f, "setup", r);
        ui.form_title(f, "Reading");
        int z = size, p = paper;
        if (ui.form_choice(f, "Text", &z, {"Small", "Medium", "Large"})) resize(z - size);
        if (ui.form_choice(f, "Paper", &p, {"As the system", "Light", "Dark"})) paper = p, cfg::set("academy.paper", p);
        ui.form_title(f, "On the card");
        ui.form_info(f, "Courses", many(books, ""));
        ui.form_info(f, "Pages", many(pages, ""));
        ui.form_info(f, "Made on", built);
        int n = 0;
        for (auto &q : pr.of) n += q.second.count();
        ui.form_info(f, "You've read", many(n, "lesson"));
        if (!pr.of.empty() && ui.form_button(f, "Forget what I've read", false, th.bad)) ui.ask("forget", "Forget what you've read?", "Every course starts again from its first lesson.", "Forget", true);
        ui.form_text(f, "The courses are from Wikibooks, written by its contributors and shared under Creative Commons BY-SA 4.0. The pictures are under free licences of their own.");
        ui.form_end(f);
        if (ui.agreed("forget")) { const std::string rest = pr.rest; pr = Progress(); pr.rest = rest, pr_changed = true, save_progress(), mine = nullptr, find_mine(); }
    }

    // ---------------------------------------------------------------- Core 1: where you are in the lesson and the course
    uint32_t low_at = 0;
    std::vector<Color> low_was;
    bool lower(Gfx &g) override
    {
        if (page != READ || !lesson) return false;
        const uint32_t now = os::millis();
        if (ui.anim && now - low_at < 160 && low_was.size() == (size_t)(LW * LH)) { memcpy(g.px, low_was.data(), LW * LH * 2); return true; }
        low_at = now;
        g.fill(th.bg);
        const int w = LW - 16, n = lessons(), most = std::max(1, whole() - ui.h), pc = std::min(100, (int)(rd.off * 100 / (float)most));
        g.text(8, 6, (lesson_book ? lesson_book->b.title : "") + (n && chapter() >= 0 ? os::format(" \xE2\x80\xA2 %d of %d", chapter() + 1, n) : ""), F10, th.dim, w);
        g.text(8, 20, lesson_name(), F12B, th.text, w);
        // 200 words a minute, six letters a word
        const int left = (int)((float)lesson->bytes * (1 - std::min(1.0f, rd.off / (float)most)) / 1200);
        g.text(8, 38, left > 90 ? os::format("About %d hours left", (left + 30) / 60) : left > 1 ? os::format("About %d minutes left", left) : pc > 97 ? "The end of the lesson" : "About a minute left", F10, th.dim, w - 40);
        g.text_in({LW - 48, 36, 40, 16}, os::format("%d%%", pc), F10, th.accent, RIGHT);
        g.round({8, 54, w, 4}, 2, th.press);
        if (pc) g.round({8, 54, std::max(4, w * pc / 100), 4}, 2, th.accent);
        const int k = section(), hn = (int)lesson->heads.size();
        const auto line = [&](int y, bool now, const std::string &t) { if (now) g.round({8, y + 2, 3, 11}, 1, th.accent); g.text(18, y, t, now ? F12 : F10, now ? th.text : th.dim, w - 12); };
        const std::string then = n && chapter() >= 0 && chapter() + 1 < n ? "Next: " + lesson_book->lesson(chapter() + 1) : "";
        if (hn) line(63, true, k < 0 ? "The beginning" : lesson->plain(lesson->heads[(size_t)k]));
        if (k + 1 < hn) line(79, false, lesson->plain(lesson->heads[(size_t)k + 1]));
        else if (!then.empty()) line(hn ? 79 : 66, false, then);
        const std::pair<const char *, const char *> K[] = {{"Space", "Page"}, {", /", "Links"}, {"c", "Contents"}, {"n p", "Lessons"}, {"= -", "Text"}, {"\\", night() ? "Light" : "Dark"}};
        for (int i = 0; i < 6; i++) {
            const int kx = 6 + i % 3 * 78, ky = 100 + i / 3 * 17, kw = text_w(K[i].first, F10) + 8;
            g.round({kx, ky, kw, 14}, 4, th.card);
            g.text_in({kx, ky, kw, 14}, K[i].first, F10, th.accent, CENTER);
            g.text(kx + kw + 4, ky, K[i].second, F10, th.dim, 76 - kw - 4);
        }
        low_was.assign(g.px, g.px + LW * LH);
        return true;
    }
    std::vector<Hint> hints() override
    {
        if (page == SEARCH) return {{"letters", "What you'd like to learn"}, {"Enter", "Open the first"}, {"Fn arrows", "Choose another"}, {"Fn Esc", "Back"}};
        if (page == CONTENTS) return {{"arrows", "Choose"}, {"Enter", "Go there"}, {"Alt 1 2", "Lesson, course"}, {"Del", "Back to the lesson"}};
        if (page == PICTURE) return {{"arrows", "Move it"}, {"Del", "Back to the lesson"}};
        if (page == COURSE) return {{"arrows", "Choose"}, {"Enter", "Open"}, {"m", "Read, not read"}, {"Del", "Back"}};
        if (page == HOME) return {{"letters", "Search"}, {"arrows", "Choose"}, {"Enter", "Open"}, {"Alt 1-3", "Learn, subjects, finished"}};
        return {{"arrows", "Choose"}, {"Enter", "Open"}, {"Del", "Back"}};
    }
};
}  // namespace
TANDEM_APP(academy, "Academy", I_ACADEMY, OURS, Academy, 20, 7, false, "Free courses from Wikibooks, without a network: 3,000 of them, with pictures and formulas")
