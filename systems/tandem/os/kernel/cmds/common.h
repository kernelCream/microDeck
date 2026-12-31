// Helpers shared by the command implementations.
#pragma once
#include "../os.h"
#include "../vfs.h"
#include "../util.h"
#include "../users.h"
#include <string>
#include <vector>
#include <functional>

namespace cmd {

using os::out;

using os::eprintf;

// Open an input operand ("-" = stdin). Prints "cmd: name: error" and returns false on failure.
bool open_in(const char *cmd, const std::string &path, os::FileP *f);
// Read every line of each operand (stdin when none). fn gets (line, had_newline, file name).
// Returns 1 if any operand failed, 0 otherwise. Stops early when fn returns false.
int each_line(const char *cmd, const std::vector<std::string> &files, const std::function<bool(const std::string &, bool, const std::string &)> &fn);
// Whole contents of an operand.
bool slurp(const char *cmd, const std::string &path, std::string *data);
std::vector<std::string> operands(int argc, char **argv, int from);
bool stop();   // ^C / kill: the command should stop now

// Terminal facts for formatting output.
int term_cols();
bool color_ok(const char *when);   // --color=auto/always/never against stdout

// Parse sizes like 10K, 4M, 512 (with optional b=512 suffix). false on junk.
bool parse_size(const std::string &s, long long *v);
// Parse a mode for chmod: octal or symbolic (u+x,go-w), applied to old.
bool parse_mode(const std::string &s, unsigned old, bool isdir, unsigned *out, int umask);
std::string fmt_time(time_t t, bool recent_style);   // ls -l style dates

// Recursive walk (find, du, cp -r, rm -r, chmod -R). fn returns false to skip a directory's children.
void walk(const std::string &path, const std::function<bool(const std::string &, const vfs::Stat &, int depth)> &fn, int depth = 0, bool follow = false);

}  // namespace cmd
