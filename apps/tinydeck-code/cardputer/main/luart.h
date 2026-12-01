// Lua 5.4 on the TinyDeck: running a program (in its own task, stoppable at any moment), the
// terminal's REPL, and syntax checking for the editor.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <string>

namespace luart {
struct Host {
    void (*out)(const char *s, int n, int kind);     // the terminal: kind 0 output, 1 error, 2 note
    void (*gfx)(const uint8_t *cmds, int n);        // drawing commands for the CYD
    void (*canvas)(bool on);                        // a program started (or stopped) drawing on the CYD
    void (*lcd)(bool on);                           // ... on the Cardputer: the screen is the program's
    void (*lcd_flip)();                             // show the Cardputer's framebuffer
    bool (*read)(const std::string &name, std::string &out);   // require()
};
struct Result {
    bool error;
    std::string file, msg, trace;
    int line;
};

void init(const Host &h);
// syntax only: false with the line, columns and message of the first error
bool check(const char *src, size_t n, const char *name, int *line, int *c0, int *c1, std::string *msg);
bool run(const std::string &src, const std::string &name);
void repl(const std::string &line);
void stop();
bool busy();            // a program (or a REPL line) is running
bool take_result(Result *r);   // a run finished: how
const char *running_name();
// input
void key_down(int key);
void touch(int x, int y, bool down);
int mem_kb();           // Lua's memory now
}
