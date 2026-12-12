// Files: the SD card and the deck's own flash, from Home.
//   Storage        the SD card, SnakeByte's files (MicroPython's "vfs"), dark116's ("rootfs"), the flash map
//   a folder       folders first; Enter opens, ` (or ,) goes up, Tab the actions, a letter jumps to it
//   a file         its text, wrapped (or a hex dump: Tab switches); ; . a line, [ ] or Space a page
//   actions        info, rename, delete, new folder, copy / cut and paste (in the background), sort,
//                  hidden files. The flash's file systems are only read (mounted read-only).
#include "app.h"
#include "menu.h"
#include "view_files.h"
#include "sdcard.h"
#include "esp_littlefs.h"
#include "esp_partition.h"
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_timer.h"
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>
#include <time.h>
#include <string>
#include <vector>
#include <algorithm>

namespace {

const uint16_t ACC = APPS[A_FILES].accent;

// ================================================================ where files live
struct Store { const char *label, *mount, *name; int kind; bool ro; };
const Store STORES[] = {
    {nullptr, "/sd", "SD card", FK_SD, false},
    {"vfs", "/vfs", "SnakeByte files", FK_SNAKE, true},
    {"rootfs", "/rootfs", "dark116 files", FK_TERM, true},
};
constexpr int NSTORES = 3;
bool s_mounted[NSTORES];

bool mount(int i)
{
    if (i == 0) return sdcard::mounted() || sdcard::mount();
    if (s_mounted[i]) return true;
    if (!esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, STORES[i].label)) return false;
    esp_vfs_littlefs_conf_t c = {};
    c.base_path = STORES[i].mount;
    c.partition_label = STORES[i].label;
    c.format_if_mount_failed = 0;
    c.read_only = 1;   // another firmware's files: look, don't touch
    s_mounted[i] = esp_vfs_littlefs_register(&c) == ESP_OK;
    return s_mounted[i];
}
void unmount_all()
{
    for (int i = 1; i < NSTORES; i++)
        if (s_mounted[i]) { esp_vfs_littlefs_unregister(STORES[i].label); s_mounted[i] = false; }
}
int store_of(const std::string &p)
{
    for (int i = 0; i < NSTORES; i++) {
        size_t n = strlen(STORES[i].mount);
        if (!p.compare(0, n, STORES[i].mount) && (p.size() == n || p[n] == '/')) return i;
    }
    return 0;
}
bool read_only(const std::string &p) { return STORES[store_of(p)].ro; }

// ================================================================ small things
std::string human(uint64_t n)
{
    char b[24];
    if (n < 1024) snprintf(b, sizeof b, "%u B", (unsigned)n);
    else if (n < 1024 * 1024) snprintf(b, sizeof b, n < 10 * 1024 ? "%.1f KB" : "%.0f KB", n / 1024.0);
    else if (n < 1024ull * 1024 * 1024) snprintf(b, sizeof b, n < 10ull * 1024 * 1024 ? "%.1f MB" : "%.0f MB", n / 1048576.0);
    else snprintf(b, sizeof b, "%.1f GB", n / 1073741824.0);
    return b;
}
std::string date_str(time_t t)
{
    if (t < 946684800) return "unknown";   // before 2000: written while the clock wasn't set
    struct tm tm;
    gmtime_r(&t, &tm);
    char b[32];
    strftime(b, sizeof b, "%d %b %Y, %H:%M", &tm);
    return b;
}
std::string base_name(const std::string &p) { size_t s = p.rfind('/'); return s == std::string::npos ? p : p.substr(s + 1); }
std::string parent_of(const std::string &p) { size_t s = p.rfind('/'); return s == std::string::npos || s == 0 ? std::string("/") : p.substr(0, s); }
std::string ext_of(const std::string &n)
{
    size_t d = n.rfind('.');
    if (d == std::string::npos || d == 0) return "";
    std::string e = n.substr(d + 1);
    for (char &c : e) c = (char)tolower((unsigned char)c);
    return e;
}
int kind_of_file(const std::string &n)
{
    std::string e = ext_of(n);
    static const char *TEXT[] = {"txt", "md", "csv", "tsv", "json", "log", "ini", "cfg", "conf", "xml", "html", "htm", "yml", "yaml", "srt"};
    static const char *CODE[] = {"py", "c", "h", "cpp", "hpp", "js", "sh", "lua", "rs", "go", "java", "ino"};
    static const char *IMG[] = {"png", "jpg", "jpeg", "bmp", "gif", "webp", "ppm"};
    for (auto x : TEXT) if (e == x) return FK_TEXT;
    for (auto x : CODE) if (e == x) return FK_CODE;
    for (auto x : IMG) if (e == x) return FK_IMAGE;
    return FK_FILE;
}
const char *kind_word(int k, bool dir)
{
    if (dir) return "folder";
    switch (k) {
        case FK_TEXT: return "text";
        case FK_CODE: return "code";
        case FK_IMAGE: return "picture";
        default: return "file";
    }
}
std::string pretty_path(const std::string &p)
{
    int s = store_of(p);
    std::string rest = p.substr(strlen(STORES[s].mount));
    for (char &c : rest) if (c == '/') c = '/';
    std::string out = STORES[s].name;
    size_t a = 0;
    while (a < rest.size()) {
        while (a < rest.size() && rest[a] == '/') a++;
        size_t b = rest.find('/', a);
        if (b == std::string::npos) b = rest.size();
        if (b > a) out += " / " + rest.substr(a, b - a);
        a = b;
    }
    return out;
}
bool is_dir(const std::string &p) { struct stat st; return stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode); }
bool valid_name(const std::string &n) { return !n.empty() && n != "." && n != ".." && n.find_first_of("/\\:*?\"<>|") == std::string::npos; }

// a folder and all in it
bool remove_all(const std::string &p)
{
    if (!is_dir(p)) return unlink(p.c_str()) == 0;
    DIR *d = opendir(p.c_str());
    if (d) {
        struct dirent *e;
        std::vector<std::string> names;
        while ((e = readdir(d))) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) names.push_back(e->d_name);
        closedir(d);
        for (auto &n : names) remove_all(p + "/" + n);
    }
    return rmdir(p.c_str()) == 0;
}

// the sort and whether dot files show, kept while Home runs
int s_sort = 0;   // 0 name, 1 size, 2 date
bool s_hidden = true;
const char *const SORT_NAMES[3] = {"name", "size", "date"};

// ================================================================ copying, a little each frame
struct Clip { std::string path; bool cut = false, have = false; } s_clip;
struct Job {
    bool on = false, cut = false;
    std::vector<std::pair<std::string, std::string>> files;   // from, to (folders made first)
    std::vector<std::string> sources;                         // to delete once copied (a cut)
    size_t i = 0;
    uint64_t done = 0, total = 0;
    FILE *in = nullptr, *out = nullptr;
    std::string dest_dir, err;
} s_job;

void plan(const std::string &from, const std::string &to)
{
    struct stat st;
    if (stat(from.c_str(), &st) != 0) return;
    if (S_ISDIR(st.st_mode)) {
        mkdir(to.c_str(), 0777);
        DIR *d = opendir(from.c_str());
        if (!d) return;
        struct dirent *e;
        std::vector<std::string> names;
        while ((e = readdir(d))) if (strcmp(e->d_name, ".") && strcmp(e->d_name, "..")) names.push_back(e->d_name);
        closedir(d);
        for (auto &n : names) plan(from + "/" + n, to + "/" + n);
    } else {
        s_job.files.push_back({from, to});
        s_job.total += (uint64_t)st.st_size;
    }
}

// a free name for `name` in `dir` ("notes copy.txt", "notes copy 2.txt")
std::string free_name(const std::string &dir, const std::string &name)
{
    struct stat st;
    std::string p = dir + "/" + name;
    if (stat(p.c_str(), &st) != 0) return p;
    size_t dot = name.rfind('.');
    if (dot == 0 || is_dir(p)) dot = std::string::npos;
    std::string stem = dot == std::string::npos ? name : name.substr(0, dot), ext = dot == std::string::npos ? "" : name.substr(dot);
    for (int k = 1; k < 1000; k++) {
        p = dir + "/" + stem + (k == 1 ? " copy" : " copy " + std::to_string(k)) + ext;
        if (stat(p.c_str(), &st) != 0) return p;
    }
    return p;
}

bool paste_into(const std::string &dir)
{
    if (!s_clip.have || s_job.on) return false;
    std::string from = s_clip.path;
    if (dir == from || !dir.compare(0, from.size() + 1, from + "/")) { toast(2, "Not into itself"); return false; }
    // a cut on one file system: just a rename
    if (s_clip.cut && store_of(from) == store_of(dir)) {
        std::string to = free_name(dir, base_name(from));
        if (rename(from.c_str(), to.c_str()) == 0) { s_clip.have = false; toast(1, "Moved"); return true; }
    }
    s_job = Job();
    s_job.on = true;
    s_job.cut = s_clip.cut;
    s_job.dest_dir = dir;
    plan(from, free_name(dir, base_name(from)));
    if (s_clip.cut) s_job.sources.push_back(from);
    s_clip.have = false;
    if (s_job.files.empty()) { s_job.on = false; toast(1, "Copied"); return true; }
    return true;
}

// a slice of the copy; true when it just finished
bool job_step()
{
    static uint8_t *buf;   // only while a copy runs (8 KB that Bluetooth or SSH may need otherwise)
    const size_t BUFN = 8192;
    if (!s_job.on) { free(buf); buf = nullptr; return false; }
    if (!buf && !(buf = (uint8_t *)malloc(BUFN))) { s_job.err = "Not enough memory"; s_job.on = false; return true; }
    int64_t t0 = esp_timer_get_time();
    while (esp_timer_get_time() - t0 < 25000) {
        if (s_job.i >= s_job.files.size()) {
            for (auto &s : s_job.sources) remove_all(s);
            s_job.on = false;
            if (!s_job.err.empty()) toast(2, s_job.err.c_str());
            else toast(1, s_job.cut ? "Moved" : "Copied");
            return true;
        }
        auto &f = s_job.files[s_job.i];
        if (!s_job.in) {
            s_job.in = fopen(f.first.c_str(), "rb");
            s_job.out = fopen(f.second.c_str(), "wb");
            if (!s_job.in || !s_job.out) {
                if (s_job.in) fclose(s_job.in);
                if (s_job.out) fclose(s_job.out);
                s_job.in = s_job.out = nullptr;
                s_job.err = "Couldn't copy " + base_name(f.first);
                s_job.sources.clear();   // keep the originals
                s_job.i++;
                continue;
            }
        }
        size_t n = fread(buf, 1, BUFN, s_job.in);
        if (n && fwrite(buf, 1, n, s_job.out) != n) { s_job.err = "The card is full"; s_job.sources.clear(); n = 0; }
        s_job.done += n;
        if (n < BUFN) {
            fclose(s_job.in);
            fclose(s_job.out);
            s_job.in = s_job.out = nullptr;
            s_job.i++;
        }
    }
    return false;
}
std::string job_line()
{
    if (!s_job.on) return "";
    int pct = s_job.total ? (int)(s_job.done * 100 / s_job.total) : 0;
    return std::string(s_job.cut ? "Moving " : "Copying ") + std::to_string(pct) + "%";
}

// ================================================================ a list page (storage, the flash, a folder)
struct Row { std::string name, value; int kind = FK_FILE; uint8_t mi = 0; uint64_t size = 0; time_t mtime = 0; bool dir = false; };

class ListBase : public Page {
public:
    uint8_t page_id() override { return P_FILES; }
    int icon() override { return I_FOLDER; }
    uint16_t accent() override { return ACC; }
    void tick(float dt) override
    {
        hl_ = th::approach(hl_, (float)(sel_ - base()), 22, dt);
        if (job_step()) refresh();
    }
    bool animating() override { return fabsf(hl_ - (sel_ - base())) > 0.01f || s_job.on; }
    void draw(Gfx &g) override
    {
        MenuView m;
        build(m);
        std::string note = s_job.on ? job_line() : empty_;
        cp_draw_files(g, g_st, m, hl_, ACC, {base(), (int)rows_.size()}, note.c_str());
        if (s_job.on) {   // the copy's progress, along the bottom
            int pct = s_job.total ? (int)(s_job.done * 100 / s_job.total) : 0;
            g.fill(0, 133, 240, 2, th::LINE);
            g.fill(0, 133, 240 * pct / 100, 2, ACC);
        }
    }
    void sync(bool all) override
    {
        static uint8_t buf[LINK_MAX];
        MenuView m;
        build(m);
        int n = menu_pack(m, buf, sizeof buf);
        std::string sub = s_job.on ? job_line() : sub_;
        uint32_t h = 2166136261u;
        for (int i = 0; i < n; i++) h = (h ^ buf[i]) * 16777619u;
        for (char c : sub) h = (h ^ (uint8_t)c) * 16777619u;
        h ^= (uint32_t)rows_.size() * 31u + (uint32_t)base();
        if (!all && h == hash_) return;
        hash_ = h;
        PageMsg pm = {P_FILES, 0, (uint8_t)(base() & 255), (uint8_t)(base() >> 8), (int16_t)rows_.size(), {0}};
        snprintf(pm.title, sizeof pm.title, "%s", sub.c_str());
        lnk::send(L_PAGE, &pm, sizeof pm);
        lnk::send(L_MENU, buf, n);
    }
    void touch(uint8_t action, uint8_t index) override
    {
        if (action == TA_BACK) { back(); return; }
        int i = base() + index;
        if (i < 0 || i >= (int)rows_.size()) return;
        sel_ = i;
        if (action == TA_OK) open(i);
    }
    void key(const kbd::Event &e) override
    {
        int n = (int)rows_.size();
        if (e.key == kbd::K_TAB) { actions(); return; }
        if (e.key == kbd::K_LBRACKET || e.key == kbd::K_RBRACKET || e.nav == kbd::N_PGUP || e.nav == kbd::N_PGDN) {
            if (n) select(sel_ + ((e.key == kbd::K_LBRACKET || e.nav == kbd::N_PGUP) ? -6 : 6));
            return;
        }
        switch (e.nav) {
            case kbd::N_UP: if (n) select(sel_ > 0 ? sel_ - 1 : n - 1); return;
            case kbd::N_DOWN: if (n) select(sel_ + 1 < n ? sel_ + 1 : 0); return;
            case kbd::N_OK: case kbd::N_RIGHT: if (n) open(sel_); return;
            case kbd::N_BACK: case kbd::N_LEFT: back(); return;
            default: break;
        }
        if (e.key == kbd::K_BS && n) { erase(sel_); return; }
        // a letter: the next row that starts with it
        if (e.ch && isalnum((unsigned char)e.ch) && !e.ctrl) {
            for (int k = 1; k <= n; k++) {
                int i = (sel_ + k) % n;
                if (tolower((unsigned char)rows_[i].name[0]) == tolower((unsigned char)e.ch)) { select(i); return; }
            }
        }
    }

protected:
    virtual void open(int i) = 0;
    virtual void actions() {}
    virtual void erase(int i) { (void)i; }
    virtual void refresh() {}
    virtual void back() { nav::pop(); }

    void select(int i)
    {
        int n = (int)rows_.size();
        if (i < 0) i = 0;
        if (i >= n) i = n - 1;
        sel_ = i;
        if (sel_ < top_) top_ = sel_;
        if (sel_ >= top_ + 6) top_ = sel_ - 5;
    }
    // the 24 rows sent: a window round the pick
    int base() const
    {
        int n = (int)rows_.size(), b = top_ - 9;
        if (b > n - 24) b = n - 24;
        return b < 0 ? 0 : b;
    }
    void build(MenuView &m)
    {
        memset(&m, 0, sizeof m);
        snprintf(m.title, sizeof m.title, "%s", title_.c_str());
        int b = base(), n = (int)rows_.size() - b;
        if (n > 24) n = 24;
        m.n = (uint8_t)(n > 0 ? n : 0);
        m.sel = (uint8_t)(sel_ - b);
        m.top = (uint8_t)(top_ - b);
        for (int i = 0; i < m.n; i++) {
            const Row &r = rows_[b + i];
            snprintf(m.items[i].label, sizeof m.items[i].label, "%s", r.name.c_str());
            snprintf(m.items[i].value, sizeof m.items[i].value, "%s", r.value.c_str());
            m.items[i].flags = fk_flags(r.kind, r.mi);
            m.flags |= r.value.empty() ? 0 : 1;
        }
    }

    std::vector<Row> rows_;
    std::string title_, sub_, empty_ = "Nothing here";
    int sel_ = 0, top_ = 0;
    float hl_ = 0;
    uint32_t hash_ = 0;
};

Page *make_folder(const std::string &path, const std::string &title);
Page *make_viewer(const std::string &path);
Page *make_partitions();

// a page of facts (Info), drawn like a file being read
class Facts : public Page {
public:
    Facts(const std::string &title, const std::string &sub, const std::string &body) : title_(title), sub_(sub)
    {
        size_t a = 0;
        while (a < body.size()) {
            size_t b = body.find('\n', a);
            if (b == std::string::npos) b = body.size();
            lines_.push_back(body.substr(a, b - a));
            a = b + 1;
        }
    }
    uint8_t page_id() override { return P_FVIEW; }
    uint16_t accent() override { return ACC; }
    void tick(float) override { job_step(); }
    void key(const kbd::Event &e) override
    {
        if (e.nav == kbd::N_DOWN && first_ + 8 < (int)lines_.size()) first_++;
        else if (e.nav == kbd::N_UP && first_ > 0) first_--;
        else if (e.nav == kbd::N_BACK || e.nav == kbd::N_LEFT || e.nav == kbd::N_OK) nav::pop();
    }
    void touch(uint8_t action, uint8_t index) override
    {
        if (action == TA_BACK) nav::pop();
        else if (action == TA_SCROLL) {   // a finger dragging the page
            first_ += index - 128;
            if (first_ > (int)lines_.size() - 8) first_ = (int)lines_.size() - 8;
            if (first_ < 0) first_ = 0;
        }
    }
    void draw(Gfx &g) override
    {
        const char *ls[12];
        int lens[12], n = 0;
        for (int i = first_; i < (int)lines_.size() && n < 8; i++, n++) { ls[n] = lines_[i].c_str(); lens[n] = (int)lines_[i].size(); }
        cp_draw_fview(g, g_st, title_.c_str(), "", ls, lens, n, false, 100, ACC);
    }
    void sync(bool all) override
    {
        if (!all && sent_) return;
        sent_ = true;
        std::string s = "#" + title_ + "\n#" + sub_ + "\n";
        for (auto &l : lines_) s += l + "\n";
        PageMsg pm = {P_FVIEW, 0, 0, 0, -1, {0}};
        lnk::send(L_PAGE, &pm, sizeof pm);
        lnk::text(s.c_str(), 0);
    }

private:
    std::string title_, sub_;
    std::vector<std::string> lines_;
    int first_ = 0;
    bool sent_ = false;
};
Page *facts(const std::string &title, const std::string &body, const std::string &sub = "") { return new Facts(title, sub, body); }

// ---------------------------------------------------------------- Storage: the top
class Root : public ListBase {
public:
    Root() { title_ = "Files"; sub_ = "The SD card and this deck's flash"; }
    void enter() override
    {
        int keep = sel_;
        rows_.clear();
        for (int i = 0; i < NSTORES; i++) {
            Row r;
            r.name = STORES[i].name;
            r.kind = STORES[i].kind;
            bool ok = mount(i);
            if (i == 0) {
                uint64_t total = 0, free_b = 0;
                int type = 0;
                if (ok && sdcard::info(&total, &free_b, &type)) r.value = human(free_b) + " free";
                else { r.value = "no card"; r.mi = MI_DISABLED; }
            } else {
                size_t total = 0, used = 0;
                if (ok && esp_littlefs_info(STORES[i].label, &total, &used) == ESP_OK) r.value = human(used) + " used";
                else { r.value = "empty"; r.mi = MI_DISABLED; }
            }
            rows_.push_back(r);
        }
        Row f;
        f.name = "Flash";
        f.kind = FK_FLASH;
        f.value = "partitions";
        rows_.push_back(f);
        select(keep);
        hash_ = 0;
    }
    void leave() override {}
    ~Root() override { unmount_all(); }

protected:
    void open(int i) override
    {
        if (i == NSTORES) { nav::push(make_partitions()); return; }
        if (rows_[i].mi & MI_DISABLED) {
            toast(2, i == 0 ? "No SD card" : "Nothing readable there");
            return;
        }
        nav::push(make_folder(STORES[i].mount, STORES[i].name));
    }
    void back() override
    {
        if (s_job.on) { toast(0, "Still copying: wait a moment"); return; }
        nav::pop();
    }
};

// ---------------------------------------------------------------- the flash's partitions
class Parts : public ListBase {
public:
    Parts()
    {
        title_ = "Flash";
        sub_ = "The partitions of this deck's 8 MB flash";
        const esp_partition_t *run = esp_ota_get_running_partition();
        esp_partition_iterator_t it = esp_partition_find(ESP_PARTITION_TYPE_ANY, ESP_PARTITION_SUBTYPE_ANY, nullptr);
        for (; it; it = esp_partition_next(it)) {
            const esp_partition_t *p = esp_partition_get(it);
            parts_.push_back(p);
            Row r;
            r.name = p->label;
            r.kind = p->type == ESP_PARTITION_TYPE_APP ? FK_APP : FK_PART;
            r.value = human(p->size);
            if (p == run) r.value = "running, " + r.value;
            rows_.push_back(r);
        }
        esp_partition_iterator_release(it);
    }

protected:
    std::vector<const esp_partition_t *> parts_;
    void open(int i) override
    {
        const esp_partition_t *p = parts_[i];
        char b[200];
        std::string s;
        snprintf(b, sizeof b, "Starts at: 0x%06X\nSize: %s (0x%X bytes)\n", (unsigned)p->address, human(p->size).c_str(), (unsigned)p->size);
        s += b;
        if (p->type == ESP_PARTITION_TYPE_APP) {
            esp_app_desc_t d;
            s += "Kind: firmware\n";
            if (esp_ota_get_partition_description(p, &d) == ESP_OK) {
                snprintf(b, sizeof b, "Holds: %s\nVersion: %s\nBuilt: %s %s\nESP-IDF: %s\n", d.project_name, d.version, d.date, d.time, d.idf_ver);
                s += b;
            } else s += "Holds: nothing\n";
        } else {
            const char *k = p->subtype == ESP_PARTITION_SUBTYPE_DATA_NVS ? "settings (NVS)" : p->subtype == ESP_PARTITION_SUBTYPE_DATA_OTA ? "which firmware boots"
                          : p->subtype == ESP_PARTITION_SUBTYPE_DATA_FAT ? "FAT file system" : p->subtype == 0x83 ? "LittleFS file system" : "data";
            snprintf(b, sizeof b, "Kind: %s (0x%02X)\n", k, p->subtype);
            s += b;
        }
        nav::push(facts(p->label, s, p->type == ESP_PARTITION_TYPE_APP ? "firmware partition" : "data partition"));
    }
};

// ---------------------------------------------------------------- a folder
class Folder : public ListBase {
public:
    Folder(const std::string &path, const std::string &title) : path_(path)
    {
        title_ = title;
        sub_ = pretty_path(path);
        empty_ = "This folder is empty";
    }
    void enter() override
    {
        std::string keep = sel_ < (int)rows_.size() ? rows_[sel_].name : want_;
        sel_ = 0;
        load();
        for (int i = 0; i < (int)rows_.size(); i++) if (rows_[i].name == keep) { select(i); break; }
        if (sel_ >= (int)rows_.size()) select((int)rows_.size() - 1);
        if (sel_ < 0) sel_ = 0;
        hash_ = 0;
    }
    void leave() override
    {
        if (sel_ < (int)rows_.size()) want_ = rows_[sel_].name;
        rows_.clear();   // a deep path doesn't keep every folder above it in memory
        rows_.shrink_to_fit();
    }

protected:
    std::string path_, want_;

    void load()
    {
        rows_.clear();
        DIR *d = opendir(path_.c_str());
        if (!d) { empty_ = "Can't open this folder"; return; }
        struct dirent *e;
        while ((e = readdir(d))) {
            if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
            if (!s_hidden && e->d_name[0] == '.') continue;
            if (rows_.size() >= 1500) { empty_ = "Only the first 1500 shown"; break; }
            Row r;
            r.name = e->d_name;
            struct stat st;
            std::string full = path_ + "/" + r.name;
            if (stat(full.c_str(), &st) == 0) {
                r.dir = S_ISDIR(st.st_mode);
                r.size = r.dir ? 0 : (uint64_t)st.st_size;
                r.mtime = st.st_mtime;
            } else r.dir = e->d_type == DT_DIR;
            r.kind = r.dir ? FK_DIR : kind_of_file(r.name);
            r.value = r.dir ? "" : human(r.size);
            rows_.push_back(std::move(r));
        }
        closedir(d);
        std::sort(rows_.begin(), rows_.end(), [](const Row &a, const Row &b) {
            if (a.dir != b.dir) return a.dir;
            if (s_sort == 1 && a.size != b.size) return a.size > b.size;
            if (s_sort == 2 && a.mtime != b.mtime) return a.mtime > b.mtime;
            return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
        });
    }
    void refresh() override
    {
        if (sel_ < (int)rows_.size()) want_ = rows_[sel_].name;
        rows_.clear();
        sel_ = 1 << 20;   // enter() picks want_ again
        enter();
    }
    std::string full(int i) const { return path_ + "/" + rows_[i].name; }

    void open(int i) override
    {
        const Row &r = rows_[i];
        if (r.dir) nav::push(make_folder(full(i), r.name));
        else nav::push(make_viewer(full(i)));
    }

    void erase(int i) override
    {
        if (read_only(path_)) { toast(2, "The flash's files are read-only here"); return; }
        std::string p = full(i), n = rows_[i].name;
        bool dir = rows_[i].dir;
        MenuPage *m = new MenuPage("Files", I_FOLDER, ACC);
        m->set_title(std::string("Delete ") + (dir ? "folder" : "file") + "?");
        MenuItem a;
        a.label = "Delete " + n;
        a.flags = MI_DANGER;
        a.action = [p, dir]() {
            bool ok = remove_all(p);
            toast(ok ? 1 : 2, ok ? (dir ? "Folder deleted" : "Deleted") : "Couldn't delete it");
            nav::pop();
        };
        m->items.push_back(a);
        MenuItem c;
        c.label = "Keep it";
        c.action = []() { nav::pop(); };
        m->items.push_back(c);
        m->select(1);
        nav::push(m);
    }

    void actions() override
    {
        bool ro = read_only(path_), any = !rows_.empty();
        std::string here = path_;
        std::string p = any ? full(sel_) : "", n = any ? rows_[sel_].name : "";
        bool dir = any && rows_[sel_].dir;
        Folder *self = this;
        MenuPage *m = new MenuPage("Files", I_FOLDER, ACC);
        m->set_title(any ? n : "This folder");
        auto add = [&](const char *label, std::function<void()> f, uint8_t flags = 0) {
            MenuItem it;
            it.label = label;
            it.action = f;
            it.flags = flags;
            m->items.push_back(it);
        };
        if (any) {
            add(dir ? "Open" : "View", [self]() { nav::pop(); self->open(self->sel_); });
            add("Info", [p, n, dir]() {
                nav::pop();
                struct stat st;
                std::string s;
                if (stat(p.c_str(), &st) == 0) {
                    int files = 0;
                    if (dir) { DIR *d = opendir(p.c_str()); struct dirent *e; while (d && (e = readdir(d))) files += strcmp(e->d_name, ".") && strcmp(e->d_name, ".."); if (d) closedir(d); }
                    s += std::string("Kind: ") + kind_word(kind_of_file(n), dir) + "\n";
                    if (dir) s += "Holds: " + std::to_string(files) + (files == 1 ? " item\n" : " items\n");
                    else s += "Size: " + human((uint64_t)st.st_size) + " (" + std::to_string((long long)st.st_size) + " bytes)\n";
                    s += "Changed: " + date_str(st.st_mtime) + "\n";
                }
                s += "In: " + pretty_path(parent_of(p)) + "\n";
                s += read_only(p) ? "Read-only here: it belongs to another firmware\n" : "";
                nav::push(facts(n, s, "Info"));
            });
            add("Copy", [p]() { nav::pop(); s_clip = {p, false, true}; toast(0, "Copied: open a folder, Tab, Paste"); });
            if (!ro) {
                add("Cut", [p]() { nav::pop(); s_clip = {p, true, true}; toast(0, "Cut: open a folder, Tab, Paste"); });
                add("Rename", [p, n, self]() {
                    nav::pop();
                    nav::push(new TextInputPage("Rename", "A new name", n, false, [p, self](const std::string &t) {
                        if (!valid_name(t)) { toast(2, "Not a name a file can have"); return; }
                        std::string to = parent_of(p) + "/" + t;
                        if (to == p) return;
                        struct stat st;
                        if (stat(to.c_str(), &st) == 0) { toast(2, "That name is taken"); return; }
                        if (rename(p.c_str(), to.c_str()) == 0) { self->want_ = t; self->sel_ = 1 << 20; self->refresh(); toast(1, "Renamed"); }
                        else toast(2, "Couldn't rename it");
                    }));
                });
                add("Delete", [self]() { nav::pop(); self->erase(self->sel_); }, MI_DANGER);
            }
        }
        if (!ro) {
            if (s_clip.have) {
                std::string what = std::string(s_clip.cut ? "Move " : "Paste ") + base_name(s_clip.path) + " here";
                add(what.c_str(), [here, self]() { nav::pop(); if (paste_into(here)) self->refresh(); });
            }
            add("New folder", [here, self]() {
                nav::pop();
                nav::push(new TextInputPage("New folder", "Its name", "", false, [here, self](const std::string &t) {
                    if (!valid_name(t)) { toast(2, "Not a name a folder can have"); return; }
                    std::string to = here + "/" + t;
                    if (mkdir(to.c_str(), 0777) == 0) { self->want_ = t; self->sel_ = 1 << 20; self->refresh(); toast(1, "Folder made"); }
                    else toast(2, "Couldn't make it");
                }));
            });
        }
        MenuItem srt;
        srt.label = "Sort by";
        srt.value = []() { return std::string(SORT_NAMES[s_sort]); };
        srt.change = [self](int d) { s_sort = (s_sort + 3 + d) % 3; };
        m->items.push_back(srt);
        MenuItem hid;
        hid.label = "Hidden files";
        hid.value = []() { return std::string(s_hidden ? "\x01" : "\x02"); };
        hid.change = [](int) { s_hidden = !s_hidden; };
        m->items.push_back(hid);
        nav::push(m);
    }
};

// ---------------------------------------------------------------- a file
class Viewer : public Page {
public:
    explicit Viewer(const std::string &path) : path_(path), name_(base_name(path))
    {
        struct stat st;
        size_ = stat(path.c_str(), &st) == 0 ? (uint64_t)st.st_size : 0;
        FILE *f = fopen(path.c_str(), "rb");
        if (f) {
            static const size_t MAX = 48 * 1024;
            text_.resize(size_ < MAX ? (size_t)size_ : MAX);
            text_.resize(fread(&text_[0], 1, text_.size(), f));
            fclose(f);
        } else err_ = true;
        // binary? NULs, or many control characters, in the start
        int bad = 0, n = (int)std::min<size_t>(text_.size(), 1024);
        for (int i = 0; i < n; i++) {
            unsigned char c = (unsigned char)text_[i];
            if (c == 0) { bad = n; break; }
            if (c < 32 && c != '\n' && c != '\r' && c != '\t') bad++;
        }
        hex_ = n > 0 && bad * 20 > n;
        if (hex_) { text_.clear(); text_.shrink_to_fit(); }
        else clean();
    }
    uint8_t page_id() override { return P_FVIEW; }
    int icon() override { return I_DOC; }
    void tick(float) override { job_step(); }   // a copy carries on while you read
    uint16_t accent() override { return ACC; }

    void key(const kbd::Event &e) override
    {
        int page = 7;
        if (e.key == kbd::K_TAB) { switch_mode(); return; }
        if (e.key == kbd::K_SPACE || e.key == kbd::K_RBRACKET || e.nav == kbd::N_PGDN) { scroll(page); return; }
        if (e.key == kbd::K_LBRACKET || e.nav == kbd::N_PGUP) { scroll(-page); return; }
        switch (e.nav) {
            case kbd::N_UP: scroll(-1); return;
            case kbd::N_DOWN: scroll(1); return;
            case kbd::N_BACK: case kbd::N_LEFT: nav::pop(); return;
            default: break;
        }
    }
    void touch(uint8_t action, uint8_t index) override
    {
        if (action == TA_BACK) nav::pop();
        else if (action == TA_LEFT) scroll(-12);
        else if (action == TA_RIGHT) scroll(12);
        else if (action == TA_SCROLL) scroll(index - 128);   // a finger dragging the page
        (void)index;
    }
    void draw(Gfx &g) override
    {
        if (!hex_ && !wrapped_) wrap(g);
        const char *ls[12];
        int lens[12], n = 0;
        std::vector<std::string> hx;
        if (hex_) {
            hex_lines(line_, 8, false, hx);
            for (auto &s : hx) { ls[n] = s.c_str(); lens[n] = (int)s.size(); n++; }
        } else {
            for (int i = line_; i < (int)cp_.size() && n < 8; i++, n++) { ls[n] = text_.data() + cp_[i]; lens[n] = line_len(cp_, i); }
        }
        cp_draw_fview(g, g_st, name_.c_str(), err_ ? "Can't read this file" : "This file is empty", ls, lens, n, hex_, pct(), ACC);
    }
    void sync(bool all) override
    {
        std::string s = "#" + name_ + "\n#" + info() + "\n";
        if (hex_) {
            std::vector<std::string> hx;
            hex_lines(line_, 13, true, hx);
            for (auto &l : hx) { if (s.size() + l.size() + 1 > LINK_MAX - 8) break; s += l + "\n"; }
        } else if (wrapped_) {
            // the CYD's lines from the one holding the Cardputer's first
            uint32_t at = line_ < (int)cp_.size() ? cp_[line_] : (uint32_t)text_.size();
            int k = (int)(std::upper_bound(cyd_.begin(), cyd_.end(), at) - cyd_.begin()) - 1;
            if (k < 0) k = 0;
            for (int i = k; i < (int)cyd_.size() && i < k + 13; i++) {
                std::string l = text_.substr(cyd_[i], line_len(cyd_, i));
                if (s.size() + l.size() + 1 > LINK_MAX - 8) break;
                s += l + "\n";
            }
        }
        if (!all && s == last_ && pct() == last_pct_) return;
        last_ = s;
        last_pct_ = pct();
        PageMsg pm = {P_FVIEW, 0, (uint8_t)(hex_ ? 1 : 0), 0, (int16_t)pct(), {0}};
        lnk::send(L_PAGE, &pm, sizeof pm);
        lnk::text(s.c_str(), 0);
    }

private:
    std::string path_, name_, text_, last_;
    uint64_t size_ = 0;
    bool hex_ = false, err_ = false, wrapped_ = false;
    int line_ = 0, last_pct_ = -1;
    std::vector<uint32_t> cp_, cyd_;   // where each wrapped line starts (Cardputer, CYD)

    // tabs as spaces, line ends as \n, anything the fonts lack as '?' (one for each UTF-8 letter)
    void clean()
    {
        std::string o;
        o.reserve(text_.size());
        for (size_t i = 0; i < text_.size(); i++) {
            unsigned char c = (unsigned char)text_[i];
            if (c == '\r') continue;
            if (c == '\t') { o += "    "; continue; }
            if (c >= 0x80) {
                if ((c & 0xC0) == 0x80) continue;   // the rest of a UTF-8 letter
                o += '?';
                continue;
            }
            o += c < 32 && c != '\n' ? '.' : (char)c;
        }
        text_.swap(o);
    }
    static void wrap_into(Gfx &g, const IFont *f, int w, const std::string &t, std::vector<uint32_t> &out)
    {
        out.clear();
        g.s->setFont(f);
        size_t a = 0, n = t.size();
        out.push_back(0);
        int x = 0;
        size_t brk = 0, start = 0;
        for (size_t i = 0; i < n; i++) {
            char c = t[i];
            if (c == '\n') { out.push_back((uint32_t)(i + 1)); start = i + 1; x = 0; brk = 0; continue; }
            char s2[2] = {c, 0};
            int cw = g.s->textWidth(s2);
            if (c == ' ') brk = i + 1;
            if (x + cw > w && i > start) {
                size_t s = brk > start ? brk : i;
                out.push_back((uint32_t)s);
                start = s;
                x = 0;
                for (size_t k = s; k < i; k++) { s2[0] = t[k]; x += g.s->textWidth(s2); }
                brk = 0;
            }
            x += cw;
            (void)a;
        }
        if (out.size() > 1 && out.back() == n) out.pop_back();
    }
    void wrap(Gfx &g)
    {
        wrap_into(g, th::f_small(), 226, text_, cp_);
        wrap_into(g, th::f_small(), 290, text_, cyd_);
        wrapped_ = true;
        last_.clear();   // the CYD's copy can go now
    }
    int line_len(const std::vector<uint32_t> &v, int i) const
    {
        uint32_t a = v[i], b = i + 1 < (int)v.size() ? v[i + 1] : (uint32_t)text_.size();
        if (b > a && text_[b - 1] == '\n') b--;
        return (int)(b - a);
    }
    int lines() const { return hex_ ? (int)((size_ + 7) / 8) : (int)cp_.size(); }
    int pct() const
    {
        int n = lines();
        return n <= 8 ? 100 : (line_ + 8) * 100 / n > 100 ? 100 : (line_ + 8) * 100 / n;
    }
    void scroll(int d)
    {
        int mx = lines() - 8;
        line_ += d;
        if (line_ > mx) line_ = mx;
        if (line_ < 0) line_ = 0;
    }
    void switch_mode()
    {
        hex_ = !hex_;
        line_ = 0;
        if (!hex_) {
            FILE *f = fopen(path_.c_str(), "rb");
            text_.clear();
            if (f) {
                text_.resize(size_ < 48 * 1024 ? (size_t)size_ : 48 * 1024);
                text_.resize(fread(&text_[0], 1, text_.size(), f));
                fclose(f);
            }
            clean();
            wrapped_ = false;
        } else { text_.clear(); text_.shrink_to_fit(); cp_.clear(); cyd_.clear(); }
    }
    // hex lines from line `first` (8 bytes each): the CYD's with a wider offset
    void hex_lines(int first, int n, bool wide, std::vector<std::string> &out)
    {
        out.clear();
        FILE *f = fopen(path_.c_str(), "rb");
        if (!f) return;
        fseek(f, (long)first * 8, SEEK_SET);
        uint8_t b[8 * 13];
        size_t got = fread(b, 1, (size_t)n * 8, f);
        fclose(f);
        for (int l = 0; l * 8 < (int)got; l++) {
            char s[64];
            int k = snprintf(s, sizeof s, wide ? "%06X  " : (size_ > 0xFFFF ? "%05X " : "%04X "), (unsigned)((first + l) * 8));
            for (int i = 0; i < 8; i++) {
                int at = l * 8 + i;
                if (at < (int)got) k += snprintf(s + k, sizeof s - k, "%02X ", b[at]);
                else k += snprintf(s + k, sizeof s - k, "   ");
            }
            if (wide) s[k++] = ' ';
            for (int i = 0; i < 8 && l * 8 + i < (int)got; i++) { uint8_t c = b[l * 8 + i]; s[k++] = c >= 32 && c < 127 ? (char)c : '.'; }
            s[k] = 0;
            out.push_back(s);
        }
    }
    std::string info() const
    {
        if (err_) return "can't be read";
        std::string s = human(size_);
        if (hex_) {
            char b[48];
            snprintf(b, sizeof b, ", bytes %d to %d", line_ * 8, (int)std::min<uint64_t>(size_, (uint64_t)(line_ + 13) * 8));
            return s + b;
        }
        s += std::string(", ") + kind_word(kind_of_file(name_), false);
        if (size_ > text_.size() + 64) s += ", the first 48 KB";
        if (wrapped_) s += ", line " + std::to_string(line_ + 1) + " of " + std::to_string(cp_.size());
        return s;
    }
};

Page *make_folder(const std::string &path, const std::string &title) { return new Folder(path, title); }
Page *make_viewer(const std::string &path) { return new Viewer(path); }
Page *make_partitions() { return new Parts(); }

}  // namespace

Page *make_files() { return new Root(); }
