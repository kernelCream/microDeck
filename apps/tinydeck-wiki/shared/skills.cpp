#include "skills.h"
#include "asktext.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <ctype.h>
#include <string>
#include <vector>

namespace skills {
// ---------------------------------------------------------------- sums
namespace {
struct Parser {
    const char *p;
    bool ok = true;
    void ws() { while (*p == ' ') p++; }
    bool eat(const char *s)
    {
        ws();
        size_t n = strlen(s);
        if (strncmp(p, s, n) != 0) return false;
        if (isalpha((unsigned char)s[0]) && isalpha((unsigned char)p[n])) return false;
        p += n;
        return true;
    }
    double expr()
    {
        double v = term();
        for (;;) {
            if (eat("+")) v += term();
            else if (eat("-")) v -= term();
            else return v;
        }
    }
    double term()
    {
        double v = power();
        for (;;) {
            if (eat("*") || eat("x ")) v *= power();
            else if (eat("/")) { double d = power(); if (d == 0) ok = false; else v /= d; }
            else if (eat("mod")) { double d = power(); if (d == 0) ok = false; else v = fmod(v, d); }
            else if (eat("%")) {
                // 15% of 80, or 15 % 4 (the remainder)
                if (eat("of")) v = v / 100 * power();
                else { ws(); if (*p && (isdigit((unsigned char)*p) || *p == '(')) { double d = power(); if (d == 0) ok = false; else v = fmod(v, d); } else v /= 100; }
            }
            else if (*p == '(' ) v *= power();
            else return v;
        }
    }
    double power()
    {
        double b = unary();
        if (eat("^") || eat("**")) return pow(b, power());
        return b;
    }
    double unary()
    {
        if (eat("-")) return -unary();
        if (eat("+")) return unary();
        double v = atom();
        if (eat("!")) {
            if (v < 0 || v > 170 || v != floor(v)) { ok = false; return 0; }
            double f = 1;
            for (int i = 2; i <= (int)v; i++) f *= i;
            v = f;
        }
        return v;
    }
    double atom()
    {
        ws();
        if (eat("(")) { double v = expr(); if (!eat(")")) ok = false; return v; }
        // 1-3: trig (degrees), 4-6: inverse trig
        static const char *const F[] = {"sqrt", "sin", "cos", "tan", "asin", "acos", "atan", "ln", "log", "exp", "abs", "round", "floor", "ceil"};
        for (int k = 0; k < 14; k++) {
            if (!(k >= 4 && k <= 6 ? eat(F[k]) : (k >= 1 && k <= 3) ? (strncmp(p, "as", 2) && strncmp(p, "ac", 2) && strncmp(p, "at", 2) && eat(F[k])) : eat(F[k]))) continue;
            double a = unary();
            if (k >= 1 && k <= 3 && deg) a = a * M_PI / 180;
            double r = 0;
            switch (k) {
                case 0: if (a < 0) ok = false; r = sqrt(fabs(a)); break;
                case 1: r = sin(a); break;
                case 2: r = cos(a); break;
                case 3: r = tan(a); break;
                case 4: r = asin(a); break;
                case 5: r = acos(a); break;
                case 6: r = atan(a); break;
                case 7: if (a <= 0) ok = false; r = log(a); break;
                case 8: if (a <= 0) ok = false; r = log10(a); break;
                case 9: r = exp(a); break;
                case 10: r = fabs(a); break;
                case 11: r = round(a); break;
                case 12: r = floor(a); break;
                case 13: r = ceil(a); break;
            }
            if (k >= 4 && k <= 6 && deg) r = r * 180 / M_PI;
            // sin 30 = 0.5, not 0.49999999999999994
            if (fabs(r - round(r * 1e9) / 1e9) < 1e-12) r = round(r * 1e9) / 1e9;
            return r;
        }
        if (eat("pi")) return M_PI;
        if (eat("e")) return M_E;
        char *e;
        double v = strtod(p, &e);
        if (e == p) { ok = false; return 0; }
        p = e;
        return v;
    }
    bool deg = true;
};
}
static std::string lower(const std::string &s)
{
    std::string o;
    for (char c : s) o += (char)tolower((unsigned char)c);
    return o;
}
static void replace_all(std::string &s, const char *a, const char *b)
{
    size_t n = strlen(a), at = 0;
    while ((at = s.find(a, at)) != std::string::npos) { s.replace(at, n, b); at += strlen(b); }
}
bool calc(const std::string &in, double &out)
{
    std::string s = " " + lower(in) + " ";
    replace_all(s, ",", "");
    static const char *const W[][2] = {{" plus ", " + "}, {" minus ", " - "}, {" times ", " * "}, {" multiplied by ", " * "},
                                       {" divided by ", " / "}, {" over ", " / "}, {" to the power of ", " ^ "}, {" squared ", " ^ 2 "},
                                       {" cubed ", " ^ 3 "}, {" square root of ", " sqrt "}, {" root of ", " sqrt "}, {" percent of ", " % of "},
                                       {" percent ", " % "}, {"\xd7", "*"}, {"\xf7", "/"}, {" the ", " "}, {" of ", " of "}};
    for (auto &w : W) replace_all(s, w[0], w[1]);
    Parser P;
    P.p = s.c_str();
    double v = P.expr();
    P.ws();
    if (!P.ok || *P.p) return false;
    if (std::isnan(v) || std::isinf(v)) return false;
    out = v;
    return true;
}
static std::string num(double v)
{
    char b[48];
    if (fabs(v) >= 1e15 || (fabs(v) < 1e-6 && v != 0)) snprintf(b, sizeof b, "%.6g", v);
    else {
        snprintf(b, sizeof b, "%.10f", v);
        // drop the zeros at the end
        char *d = strchr(b, '.');
        if (d) { char *e = b + strlen(b) - 1; while (e > d && *e == '0') *e-- = 0; if (e == d) *e = 0; }
        // 1234567.5 -> 1,234,567.5
        std::string s = b, ip = s.substr(0, s.find('.')), fp = s.find('.') != std::string::npos ? s.substr(s.find('.')) : "";
        bool neg = !ip.empty() && ip[0] == '-';
        if (neg) ip = ip.substr(1);
        std::string g;
        for (size_t i = 0; i < ip.size(); i++) { g += ip[i]; if ((ip.size() - i - 1) % 3 == 0 && i + 1 < ip.size()) g += ','; }
        if (fp.size() > 7) fp = fp.substr(0, 7);
        return (neg ? "-" : "") + g + fp;
    }
    return b;
}
static bool looks_like_sum(const std::string &s)
{
    // digits and operators (or the words for them), nothing else
    int digits = 0, ops = 0;
    for (char c : s) { if (isdigit((unsigned char)c)) digits++; if (strchr("+-*/^%!()", c)) ops++; }
    std::string l = " " + lower(s) + " ";
    for (const char *w : {" plus ", " minus ", " times ", " divided ", " sqrt", "square root", " squared", " cubed", " percent", " of ", "sin", "cos", "tan", " log", " ln"})
        if (l.find(w) != std::string::npos) ops++;
    return digits > 0 && ops > 0;
}

// ---------------------------------------------------------------- units
struct Unit { const char *names; int dim; double f, off; const char *show; };
// dim: 1 length 2 mass 3 temperature 4 volume 5 speed 6 area 7 time 8 data 9 energy
static const Unit U[] = {
    {"m metre metres meter meters", 1, 1, 0, "m"}, {"km kilometre kilometres kilometer kilometers kms", 1, 1000, 0, "km"},
    {"cm centimetre centimetres centimeter centimeters", 1, 0.01, 0, "cm"}, {"mm millimetre millimetres millimeter millimeters", 1, 0.001, 0, "mm"},
    {"mi mile miles", 1, 1609.344, 0, "miles"}, {"yd yard yards", 1, 0.9144, 0, "yards"}, {"ft foot feet", 1, 0.3048, 0, "feet"},
    {"in inch inches", 1, 0.0254, 0, "inches"}, {"nmi nautical", 1, 1852, 0, "nautical miles"}, {"ly lightyear lightyears", 1, 9.4607e15, 0, "light-years"},
    {"kg kilo kilos kilogram kilograms", 2, 1, 0, "kg"}, {"g gram grams", 2, 0.001, 0, "g"}, {"mg milligram milligrams", 2, 1e-6, 0, "mg"},
    {"lb lbs pound pounds", 2, 0.45359237, 0, "pounds"}, {"oz ounce ounces", 2, 0.028349523, 0, "ounces"}, {"st stone stones", 2, 6.35029318, 0, "stone"},
    {"t tonne tonnes ton tons", 2, 1000, 0, "tonnes"},
    {"c celsius centigrade", 3, 1, 0, "\xb0" "C"}, {"f fahrenheit", 3, 5.0 / 9, -32, "\xb0" "F"}, {"k kelvin kelvins", 3, 1, -273.15, "K"},
    {"l litre litres liter liters", 4, 1, 0, "litres"}, {"ml millilitre millilitres milliliter milliliters", 4, 0.001, 0, "ml"},
    {"gal gallon gallons", 4, 3.785411784, 0, "US gallons"}, {"cup cups", 4, 0.2365882365, 0, "cups"}, {"pint pints", 4, 0.473176473, 0, "US pints"},
    {"floz", 4, 0.0295735296, 0, "fl oz"},
    {"kmh kph", 5, 1 / 3.6, 0, "km/h"}, {"mph", 5, 0.44704, 0, "mph"}, {"ms", 5, 1, 0, "m/s"}, {"knot knots kn", 5, 0.514444, 0, "knots"},
    {"m2 sqm", 6, 1, 0, "m\xb2"}, {"km2 sqkm", 6, 1e6, 0, "km\xb2"}, {"ha hectare hectares", 6, 1e4, 0, "hectares"}, {"acre acres", 6, 4046.8564224, 0, "acres"},
    {"sqmi mi2", 6, 2589988.110336, 0, "square miles"}, {"sqft ft2", 6, 0.09290304, 0, "square feet"},
    {"s sec secs second seconds", 7, 1, 0, "seconds"}, {"min mins minute minutes", 7, 60, 0, "minutes"}, {"h hr hrs hour hours", 7, 3600, 0, "hours"},
    {"day days", 7, 86400, 0, "days"}, {"week weeks", 7, 604800, 0, "weeks"}, {"year years yr yrs", 7, 31557600, 0, "years"},
    {"b byte bytes", 8, 1, 0, "bytes"}, {"kb kilobyte kilobytes", 8, 1024, 0, "KB"}, {"mb megabyte megabytes", 8, 1048576, 0, "MB"},
    {"gb gigabyte gigabytes", 8, 1073741824.0, 0, "GB"}, {"tb terabyte terabytes", 8, 1099511627776.0, 0, "TB"},
    {"j joule joules", 9, 1, 0, "J"}, {"kj kilojoule kilojoules", 9, 1000, 0, "kJ"}, {"cal calorie calories", 9, 4.184, 0, "cal"},
    {"kcal kilocalorie kilocalories", 9, 4184, 0, "kcal"}, {"kwh", 9, 3.6e6, 0, "kWh"},
};
static const Unit *unit_of(const std::string &w)
{
    for (auto &u : U) {
        const char *p = u.names;
        size_t n = w.size();
        while (*p) {
            while (*p == ' ') p++;
            const char *e = p;
            while (*e && *e != ' ') e++;
            if ((size_t)(e - p) == n && !memcmp(p, w.data(), n)) return &u;
            p = e;
        }
    }
    return nullptr;
}
static bool convert(const std::string &q, ask::Answer &a)
{
    // "5 km in miles", "convert 100 f to c", "how many feet in a mile", "what is 3 kg in pounds"
    std::string s = lower(q);
    replace_all(s, "km/h", "kmh");
    replace_all(s, "m/s", "ms");
    replace_all(s, "fl oz", "floz");
    replace_all(s, "square kilometres", "km2"); replace_all(s, "square kilometers", "km2"); replace_all(s, "square miles", "sqmi");
    replace_all(s, "square metres", "m2"); replace_all(s, "square meters", "m2"); replace_all(s, "square feet", "sqft");
    replace_all(s, "light years", "lightyears"); replace_all(s, "light-years", "lightyears");
    replace_all(s, "nautical miles", "nmi"); replace_all(s, "nautical mile", "nmi");
    replace_all(s, "degrees ", ""); replace_all(s, "degree ", ""); replace_all(s, "\xb0", " ");
    // the words, and numbers
    std::vector<std::string> w;
    std::string cur;
    for (size_t i = 0; i <= s.size(); i++) {
        char c = i < s.size() ? s[i] : ' ';
        bool numch = isdigit((unsigned char)c) || ((c == '.' || c == '-') && i + 1 < s.size() && isdigit((unsigned char)s[i + 1]) && (cur.empty() || c == '.'));
        if (isalnum((unsigned char)c) || numch) {
            // 5km -> 5 km
            if (!cur.empty() && isdigit((unsigned char)cur.back()) && isalpha((unsigned char)c)) { w.push_back(cur); cur.clear(); }
            cur += c;
        } else if (!cur.empty()) { w.push_back(cur); cur.clear(); }
    }
    double val = 1;
    bool have_val = false;
    const Unit *from = nullptr, *to = nullptr;
    bool how_many = s.find("how many") != std::string::npos || s.find("how much") != std::string::npos;
    for (size_t i = 0; i < w.size(); i++) {
        char *e;
        double v = strtod(w[i].c_str(), &e);
        if (*e == 0 && !w[i].empty() && (isdigit((unsigned char)w[i][0]) || w[i][0] == '-' || w[i][0] == '.')) { val = v; have_val = true; continue; }
        const Unit *u = unit_of(w[i]);
        if (!u) continue;
        // single letters only next to a number or after to/in
        if (w[i].size() == 1 && !(i > 0 && (isdigit((unsigned char)w[i - 1][0]) || w[i - 1] == "to" || w[i - 1] == "in" || w[i - 1] == "into"))) continue;
        if (w[i] == "in" || w[i] == "t" || w[i] == "s" || w[i] == "min") { if (!(i > 0 && isdigit((unsigned char)w[i - 1][0]))) continue; }
        if (!from) from = u;
        else if (!to && u->dim == from->dim && u != from) to = u;
    }
    if (!from || !to) return false;
    if (how_many) std::swap(from, to);   // how many feet in a mile: from mile to feet
    if (!have_val && !how_many) return false;
    double base = (val + from->off) * from->f;
    double r = base / to->f - to->off;
    a.kind = ask::K_SKILL;
    a.headline = num(r) + " " + to->show;
    a.label = "Conversion";
    a.text = num(val) + " " + from->show + " = " + a.headline;
    a.hl_a = (int)(num(val).size() + strlen(from->show) + 4);
    a.hl_b = (int)a.text.size();
    a.conf = 100;
    return true;
}

// ---------------------------------------------------------------- talk
static bool has(const std::string &s, const char *w) { return (" " + s + " ").find(std::string(" ") + w + " ") != std::string::npos; }
static bool chat(const std::string &q, ask::Answer &a)
{
    std::string s;
    for (auto &t : at::tokens(q)) { if (!s.empty()) s += ' '; s += t.w; }
    auto say = [&](const char *t) { a.kind = ask::K_CHAT; a.text = t; a.conf = 100; return true; };
    if (s.empty()) return false;
    if (s == "hi" || s == "hello" || s == "hey" || s == "hiya" || s == "yo" || s == "good morning" || s == "good evening" || s == "good afternoon" || s == "hello there")
        return say("Hello! Ask me a question, like \"how tall is Mount Everest?\" or \"who painted the Mona Lisa?\"");
    if (s == "thanks" || s == "thank you" || s == "thx" || s == "cheers" || s == "thank you very much" || s == "ty")
        return say("You're welcome. Ask me another one any time.");
    if (s == "how are you" || s == "how are you doing" || s == "how s it going" || s == "how do you do")
        return say("Running well on two little chips, thank you. What would you like to know?");
    if (s == "who are you" || s == "what are you" || s == "what is your name" || s == "what s your name" || s == "who made you" || s == "are you an ai")
        return say("I'm Ask, the TinyDeck's offline helper. I find answers in Simple English Wikipedia on the SD card: no internet and no AI model. "
                   "I'm good at facts (who, what, when, where, how many), sums and unit conversions.");
    if (s == "help" || s == "what can you do" || s == "what can i ask" || s == "what can i ask you" || s == "how does this work" || s == "examples")
        return say("Try: \"what is the capital of Japan\", \"when did World War 2 end\", \"who invented the telephone\", \"how many people live in "
                   "London\", \"what is photosynthesis\", \"12% of 250\", \"30 c in f\", \"5 miles in km\". Ask \"how old is he\" after a question about a person.");
    if (has(s, "time") && (s.find("what time") != std::string::npos || s == "time" || s.find("the time") != std::string::npos))
        return say("I have no clock I can trust here: the TinyDeck has no battery-backed clock and Ask stays offline.");
    if (s.find("what day") != std::string::npos || s.find("today s date") != std::string::npos || s == "date" || s.find("what is the date") != std::string::npos)
        return say("I can't know today's date: the TinyDeck has no clock that keeps time while it's off, and Ask works offline.");
    if (s.find("weather") != std::string::npos)
        return say("The weather needs the internet, and Ask is offline. I can tell you about climates, though: try \"what is the climate of Spain\".");
    if (s == "joke" || s.find("tell me a joke") != std::string::npos || s.find("a joke") != std::string::npos)
        return say("Why did the ESP32 bring two screens to the party? It wanted to be the life of the display.");
    if (s == "bye" || s == "goodbye" || s == "see you" || s == "good night")
        return say("Goodbye! Hold G0 for two seconds to go back to the TinyDeck's home.");
    return false;
}

bool answer(const std::string &q, ask::Answer &a)
{
    if (chat(q, a)) return true;
    if (convert(q, a)) return true;
    // a sum: what is left after "what is", "calculate"...
    std::string s = lower(q);
    for (const char *p : {"what is ", "what's ", "whats ", "calculate ", "compute ", "solve ", "how much is ", "work out ", "="})
        if (!s.compare(0, strlen(p), p)) { s = s.substr(strlen(p)); break; }
    while (!s.empty() && (s.back() == '?' || s.back() == ' ' || s.back() == '=')) s.pop_back();
    if (!looks_like_sum(s)) return false;
    double v;
    if (!calc(s, v)) return false;
    a.kind = ask::K_SKILL;
    a.headline = num(v);
    a.label = "Calculation";
    a.text = s + " = " + a.headline;
    a.hl_a = (int)(s.size() + 3);
    a.hl_b = (int)a.text.size();
    a.conf = 100;
    return true;
}
}  // namespace skills
