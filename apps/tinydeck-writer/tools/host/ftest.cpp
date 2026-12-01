// Files on the PC: save the sample in every format, read .odt/.docx back, compare.
#include "doc.h"
#include "layout.h"
#include "files.h"
#include "sample.h"
#include <stdio.h>
#include <string>
static std::string dump(const Doc &d)
{
    std::string o;
    for (auto &q : d.P) {
        o += std::to_string(q.style) + (q.tbl ? "T" : "") + "|" + std::to_string(q.pa.list) + "|";
        int pos = 0;
        for (auto &r : q.runs) {
            const CharAttr &a = attrs::get(r.attr);
            CharFmt f = d.char_fmt(q, r.attr);
            o += "[" + std::to_string(f.bold) + std::to_string(f.italic) + std::to_string(f.under) + " " + q.t.substr(pos, r.len) + "]";
            pos += r.len;
            (void)a;
        }
        o += "\n";
    }
    return o;
}
int main(int argc, char **argv)
{
    std::string dir = argc > 1 ? argv[1] : ".";
    Doc d;
    if (argc > 2) {   // open a given file and show it
        std::string err;
        if (!files::load(d, argv[2], &err)) { printf("load failed: %s\n", err.c_str()); return 1; }
        printf("%s", dump(d).c_str());
        printf("page %dx%d margins %d %d %d %d header '%s' footer '%s'\n", d.page.w, d.page.h, d.page.ml, d.page.mr, d.page.mt, d.page.mb, d.page.header_t.c_str(), d.page.footer_t.c_str());
        return 0;
    }
    sample_doc(d);
    d.meta.title = "The Lighthouse Report";
    lay::run(d, false, 0);
    const files::Fmt F[] = {files::F_ODT, files::F_DOCX, files::F_TXT, files::F_HTML, files::F_PDF};
    for (auto f : F) {
        std::string err, p = dir + "/sample" + files::ext_of(f);
        bool ok = files::save(d, p, f, &err);
        printf("save %-6s %s %s\n", files::ext_of(f), ok ? "ok" : "FAILED", err.c_str());
    }
    std::string a = dump(d);
    for (auto f : {files::F_ODT, files::F_DOCX}) {
        Doc e;
        std::string err, p = dir + "/sample" + files::ext_of(f);
        bool ok = files::load(e, p, &err);
        std::string b = dump(e);
        printf("load %-6s %s %s, %s\n", files::ext_of(f), ok ? "ok" : "FAILED", err.c_str(), a == b ? "same" : "DIFFERENT");
        if (a != b) {
            FILE *x = fopen((dir + "/a.txt").c_str(), "w"); fputs(a.c_str(), x); fclose(x);
            x = fopen((dir + "/b" + files::ext_of(f) + ".txt").c_str(), "w"); fputs(b.c_str(), x); fclose(x);
        }
    }
}
