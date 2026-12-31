// Text helpers shared by the shell and the commands: glob patterns, POSIX regular expressions,
// string utilities.
#pragma once
#include <string>
#include <vector>
#include <stdint.h>

namespace util {

// ---------------------------------------------------------------- glob patterns (fnmatch)
enum { FNM_PATHNAME_ = 1, FNM_PERIOD_ = 2, FNM_CASEFOLD_ = 4, FNM_NOESCAPE_ = 8 };
bool fnmatch(const char *pat, const char *str, int flags = 0);
bool has_glob(const std::string &s);   // unescaped * ? [

// ---------------------------------------------------------------- regular expressions
// POSIX basic (BRE, grep/sed default) and extended (ERE, grep -E, awk, [[ =~ ]]) syntax with the GNU
// extensions people expect: \w \W \s \S \d \b \B \< \> \| \+ \? in BRE, backreferences \1-\9.
enum { RE_EXTENDED = 1, RE_ICASE = 2, RE_NEWLINE = 4, RE_NOSUB = 8 };

struct Match {
    int so[10], eo[10];   // -1 when the group did not take part
};

class Regex {
public:
    Regex() {}
    bool compile(const std::string &pattern, int flags, std::string *err = nullptr);
    // Search s[start..n) for the leftmost match. notbol: s[start] is not at a line start.
    bool search(const char *s, size_t n, size_t start, Match *m, bool notbol = false) const;
    bool search(const std::string &s, Match *m = nullptr) const;
    int groups() const { return ngroups_; }
    bool ok() const { return !prog_.empty(); }

    struct Inst { uint8_t op; uint8_t neg; int16_t a; int32_t x, y; };
private:
    std::vector<Inst> prog_;
    std::vector<std::vector<uint8_t>> sets_;   // 32-byte bitmaps
    int ngroups_ = 0;
    int nloops_ = 0;
    int flags_ = 0;
    bool anchored_ = false;
    int first_ = -1;   // a literal byte every match starts with (fast scan), -1 unknown
    friend struct ReCompiler;
    bool run(const char *s, size_t n, size_t sp, size_t start0, Match *m, bool notbol) const;
};

// ---------------------------------------------------------------- strings
std::vector<std::string> split(const std::string &s, char sep);
std::vector<std::string> split_ws(const std::string &s);
std::string trim(const std::string &s);
std::string join(const std::vector<std::string> &v, const std::string &sep);
bool starts_with(const std::string &s, const std::string &p);
bool ends_with(const std::string &s, const std::string &p);
std::string lower(std::string s);
std::string upper(std::string s);
bool to_long(const std::string &s, long long *v, int base = 10);
bool to_double(const std::string &s, double *v);
// C-style escapes in echo -e / printf: \n \t \\ \0NNN \xHH \uHHHH, \c stops output (*stop = true)
std::string unescape(const std::string &s, bool *stop = nullptr, bool printf_style = false);
std::string shell_quote(const std::string &s);   // 'it'\''s' quoting for re-input
size_t utf8_len(const std::string &s);           // characters
int utf8_width(const std::string &s);            // terminal columns (wide CJK = 2)
std::string json_escape(const std::string &s);

}  // namespace util
