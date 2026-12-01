#include "store.h"
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <algorithm>

namespace store {

static const char *DIR_ = "/sd/notes";
static int s_tz;
static std::vector<std::string> s_pins;
static bool s_pins_loaded;

void set_tz(int minutes) { s_tz = minutes; }

static std::string path(const char *file) { return std::string(DIR_) + "/" + file; }

static void pins_load()
{
    if (s_pins_loaded) return;
    s_pins_loaded = true;
    s_pins.clear();
    FILE *f = fopen((std::string(DIR_) + "/.pinned").c_str(), "r");
    if (!f) return;
    char line[96];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = 0;
        if (line[0]) s_pins.push_back(line);
    }
    fclose(f);
}

static void pins_save()
{
    FILE *f = fopen((std::string(DIR_) + "/.pinned").c_str(), "w");
    if (!f) return;
    for (auto &p : s_pins) fprintf(f, "%s\n", p.c_str());
    fclose(f);
}

bool pinned(const char *file)
{
    pins_load();
    return std::find(s_pins.begin(), s_pins.end(), file) != s_pins.end();
}

void set_pinned(const char *file, bool on)
{
    pins_load();
    auto it = std::find(s_pins.begin(), s_pins.end(), file);
    if (on && it == s_pins.end()) s_pins.push_back(file);
    if (!on && it != s_pins.end()) s_pins.erase(it);
    pins_save();
}

uint32_t mtime(const char *file)
{
    struct stat st;
    if (stat(path(file).c_str(), &st) != 0) return 0;
    if (st.st_mtime < 1700000000) return 0;   // written while the clock wasn't set
    return (uint32_t)(st.st_mtime + s_tz * 60);
}

static bool is_note(const char *name)
{
    size_t n = strlen(name);
    return name[0] != '.' && n > 4 && !strcasecmp(name + n - 4, ".txt") && n < sizeof(Row::file);
}

void scan(std::vector<Row> &rows)
{
    rows.clear();
    pins_load();
    DIR *d = opendir(DIR_);
    if (!d) return;
    static char buf[600];
    while (struct dirent *e = readdir(d)) {
        if (!is_note(e->d_name)) continue;
        Row r = {};
        snprintf(r.file, sizeof r.file, "%s", e->d_name);
        r.mtime = mtime(r.file);
        r.pinned = pinned(r.file);
        FILE *f = fopen(path(r.file).c_str(), "r");
        int n = 0;
        if (f) { n = (int)fread(buf, 1, sizeof buf - 1, f); fclose(f); }
        buf[n] = 0;
        ntext::summary(buf, n, r.title, sizeof r.title, r.snip, sizeof r.snip);
        if (!r.title[0]) {   // nothing in it: the file's name instead
            snprintf(r.title, sizeof r.title, "%.*s", (int)strlen(r.file) - 4, r.file);
        }
        rows.push_back(r);
    }
    closedir(d);
    std::sort(rows.begin(), rows.end(), [](const Row &a, const Row &b) {
        if (a.pinned != b.pinned) return a.pinned > b.pinned;
        if (a.mtime != b.mtime) return a.mtime > b.mtime;
        return strcmp(a.file, b.file) < 0;
    });
}

bool load(const char *file, std::string &text)
{
    text.clear();
    FILE *f = fopen(path(file).c_str(), "r");
    if (!f) return false;
    static char buf[1024];
    size_t n;
    while ((n = fread(buf, 1, sizeof buf, f)) > 0 && text.size() < NOTE_MAX) text.append(buf, n);
    fclose(f);
    if (text.size() > NOTE_MAX) text.resize(NOTE_MAX);
    // Windows line ends: plain ones
    text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
    return true;
}

bool save(const char *file, const std::string &text)
{
    std::string p = path(file), tmp = p + ".tmp";
    FILE *f = fopen(tmp.c_str(), "w");
    if (!f) return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    ok &= fclose(f) == 0;
    if (!ok) { unlink(tmp.c_str()); return false; }
    unlink(p.c_str());
    return rename(tmp.c_str(), p.c_str()) == 0;
}

void remove(const char *file)
{
    unlink(path(file).c_str());
    if (pinned(file)) set_pinned(file, false);
}

std::string new_name()
{
    char name[48];
    time_t now = time(nullptr);
    struct stat st;
    if (now > 1700000000) {
        time_t local = now + s_tz * 60;
        struct tm tm;
        gmtime_r(&local, &tm);
        strftime(name, sizeof name, "note-%Y%m%d-%H%M%S.txt", &tm);
        if (stat(path(name).c_str(), &st) != 0) return name;
    }
    for (int i = 1; i < 10000; i++) {
        snprintf(name, sizeof name, "note-%04d.txt", i);
        if (stat(path(name).c_str(), &st) != 0) return name;
    }
    return "note.txt";
}

}  // namespace store
