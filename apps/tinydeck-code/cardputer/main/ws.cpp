#include "ws.h"
#include "sdcard.h"
#include "examples.h"
#include <algorithm>
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

namespace ws {
static bool s_card;
static const char *ROOT = "/sd/code";

static std::string full(const std::string &rel) { return rel.empty() ? std::string(ROOT) : std::string(ROOT) + "/" + rel; }
static const Example *example(const std::string &rel)
{
    std::string n = rel.compare(0, 9, "examples/") == 0 ? rel.substr(9) : rel;
    for (int i = 0; i < NEXAMPLES; i++) if (n == EXAMPLES[i].name) return &EXAMPLES[i];
    return nullptr;
}

bool have_card() { return s_card; }
const char *root() { return ROOT; }

bool start()
{
    s_card = sdcard::mount();
    if (!s_card) return false;
    struct stat st;
    if (stat(ROOT, &st) != 0) {
        ::mkdir(ROOT, 0775);
        ::mkdir((std::string(ROOT) + "/examples").c_str(), 0775);
        for (int i = 0; i < NEXAMPLES; i++) write(std::string("examples/") + EXAMPLES[i].name, EXAMPLES[i].text);
        write("main.lua", "-- Your program. Ctrl+R runs it.\n\nprint(\"hello\")\n");
    }
    return true;
}

bool list(const std::string &dir, std::vector<Entry> &out)
{
    out.clear();
    if (!s_card) {
        if (dir.empty()) { out.push_back({"examples", true}); return true; }
        if (dir == "examples") { for (int i = 0; i < NEXAMPLES; i++) out.push_back({EXAMPLES[i].name, false}); return true; }
        return false;
    }
    DIR *d = opendir(full(dir).c_str());
    if (!d) return false;
    while (struct dirent *e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        out.push_back({e->d_name, e->d_type == DT_DIR});
        if (out.size() > 200) break;
    }
    closedir(d);
    std::sort(out.begin(), out.end(), [](const Entry &a, const Entry &b) {
        if (a.dir != b.dir) return a.dir;
        return strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
    });
    return true;
}

static void walk(const std::string &dir, std::vector<std::string> &out, int depth)
{
    std::vector<Entry> es;
    if (depth > 4 || !list(dir, es)) return;
    for (auto &e : es) {
        std::string p = dir.empty() ? e.name : dir + "/" + e.name;
        if (e.dir) walk(p, out, depth + 1);
        else out.push_back(p);
        if (out.size() >= 400) return;
    }
}
void all_files(std::vector<std::string> &out) { out.clear(); walk("", out, 0); }

bool read(const std::string &rel, std::string &out)
{
    if (!s_card) {
        const Example *e = example(rel);
        if (!e) return false;
        out = e->text;
        return true;
    }
    FILE *f = fopen(full(rel).c_str(), "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 96 * 1024) { fclose(f); return false; }
    out.resize(n);
    size_t got = fread(&out[0], 1, n, f);
    fclose(f);
    out.resize(got);
    return true;
}
bool write(const std::string &rel, const std::string &text)
{
    if (!s_card) return false;
    // to a temporary file first, so a failed write never loses the old one
    std::string p = full(rel), tmp = p + ".~";
    FILE *f = fopen(tmp.c_str(), "wb");
    if (!f) return false;
    bool ok = fwrite(text.data(), 1, text.size(), f) == text.size();
    ok = fclose(f) == 0 && ok;
    if (!ok) { unlink(tmp.c_str()); return false; }
    unlink(p.c_str());
    return ::rename(tmp.c_str(), p.c_str()) == 0;
}
bool remove(const std::string &rel)
{
    if (!s_card) return false;
    std::string p = full(rel);
    struct stat st;
    if (stat(p.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) return rmdir(p.c_str()) == 0;
    return unlink(p.c_str()) == 0;
}
bool rename(const std::string &from, const std::string &to) { return s_card && ::rename(full(from).c_str(), full(to).c_str()) == 0; }
bool mkdir(const std::string &rel) { return s_card && ::mkdir(full(rel).c_str(), 0775) == 0; }
bool exists(const std::string &rel)
{
    if (!s_card) return example(rel) != nullptr;
    struct stat st;
    return stat(full(rel).c_str(), &st) == 0;
}
int restore_examples()
{
    if (!s_card) return 0;
    ::mkdir((std::string(ROOT) + "/examples").c_str(), 0775);
    int n = 0;
    for (int i = 0; i < NEXAMPLES; i++) n += write(std::string("examples/") + EXAMPLES[i].name, EXAMPLES[i].text);
    return n;
}
}  // namespace ws
