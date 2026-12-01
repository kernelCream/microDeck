// Ask on the PC: askq WIKIDIR "question" ...   (or questions from stdin, one a line)
#include "ask.h"
#include "wdata.h"
#include <stdio.h>
#include <string.h>
#include <chrono>
#include <iostream>
namespace plat {
uint32_t ms() { using namespace std::chrono; return (uint32_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count(); }
}
static void show(const std::string &q, ask::Context &ctx)
{
    ask::Answer a = ask::answer(q, ctx);
    static const char *K[] = {"none", "fact", "sentence", "define", "skill", "chat"};
    printf("Q: %s\n", q.c_str());
    if (!a.headline.empty()) printf("  => %s%s%s\n", a.label.empty() ? "" : (a.label + ": ").c_str(), a.headline.c_str(), "");
    std::string t = a.text;
    if (a.hl_a >= 0 && a.hl_b <= (int)t.size()) t = t.substr(0, a.hl_a) + "[" + t.substr(a.hl_a, a.hl_b - a.hl_a) + "]" + t.substr(a.hl_b);
    printf("  %s\n", t.c_str());
    printf("  (%s, conf %d, %u ms, from: %s) %s\n", K[a.kind], a.conf, a.ms, a.article >= 0 ? wd::title(a.article).c_str() : "-", a.debug.c_str());
    if (!a.also.empty()) { printf("  also:"); for (int x : a.also) printf(" [%s]", wd::title(x).c_str()); printf("\n"); }
}
int main(int argc, char **argv)
{
    std::string dir = argc > 1 ? argv[1] : ".";
    if (!wd::open(dir)) { fprintf(stderr, "no wiki in %s\n", dir.c_str()); return 1; }
    if (!ask::open(dir)) fprintf(stderr, "no ask index\n");
    ask::Context ctx;
    if (argc > 2) { for (int i = 2; i < argc; i++) show(argv[i], ctx); return 0; }
    std::string l;
    while (std::getline(std::cin, l)) { if (l.empty() || l[0] == '#') continue; show(l, ctx); }
}
