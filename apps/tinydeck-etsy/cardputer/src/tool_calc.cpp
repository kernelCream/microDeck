// Calculator: type an expression, Enter evaluates. + - * / % ^ ! ( ),
// 'x' also multiplies, functions sqrt sin cos tan asin acos atan ln log log2
// exp abs round floor ceil cbrt, constants pi e ans.
#include <math.h>
#include <vector>
#include "tool.h"

namespace tools {
using namespace ui;

struct CalcLine {
    String expr, result;
    bool err;
};

static std::vector<CalcLine> hist;
static String input;
static double ans = 0;
static bool degMode = true;
static int recall = -1;  // history index being recalled with up/down

// ---------- parser ----------

namespace {
struct Parser {
    const char* p;
    bool err;
    explicit Parser(const char* s) : p(s), err(false) {}

    void ws() {
        while (*p == ' ') p++;
    }
    bool eat(char c) {
        ws();
        if (*p == c) {
            p++;
            return true;
        }
        return false;
    }
    double toRad(double v) { return degMode ? v * M_PI / 180.0 : v; }
    double fromRad(double v) { return degMode ? v * 180.0 / M_PI : v; }

    double expr() {
        double v = term();
        for (;;) {
            if (eat('+')) v += term();
            else if (eat('-')) v -= term();
            else return v;
        }
    }
    // Starts a factor (for implicit multiplication like 2pi or 3(4+1))
    bool startsFactor() {
        ws();
        return *p == '(' || isalpha((unsigned char)*p) || isdigit((unsigned char)*p) || *p == '.';
    }
    double term() {
        double v = unary();
        for (;;) {
            ws();
            if (*p == '*' || *p == 'x') {
                p++;
                v *= unary();
            } else if (*p == '/') {
                p++;
                double d = unary();
                if (d == 0) err = true;
                v /= d;
            } else if (*p == '%') {
                p++;
                double d = unary();
                if (d == 0) err = true;
                v = fmod(v, d);
            } else if (startsFactor() && *p != 'x') {
                v *= power();
            } else {
                return v;
            }
        }
    }
    double unary() {
        if (eat('-')) return -unary();
        if (eat('+')) return unary();
        return power();
    }
    double power() {
        double b = postfix();
        if (eat('^')) return pow(b, unary());  // right associative, 2^-1 works
        return b;
    }
    double postfix() {
        double v = primary();
        while (eat('!')) {
            if (v < 0 || v > 170 || v != floor(v)) {
                err = true;
                return 0;
            }
            double f = 1;
            for (int i = 2; i <= (int)v; i++) f *= i;
            v = f;
        }
        return v;
    }
    double primary() {
        ws();
        if (eat('(')) {
            double v = expr();
            if (!eat(')') && *p) err = true;  // a missing ) at the very end is forgiven
            return v;
        }
        if (isdigit((unsigned char)*p) || *p == '.') {
            char* end;
            double v = strtod(p, &end);
            if (end == p) err = true;
            p = end;
            return v;
        }
        if (isalpha((unsigned char)*p)) {
            char name[8];
            int n = 0;
            // letters only (so sin30 works); stop at 'x', which multiplies, except in "exp"
            while (isalpha((unsigned char)*p) && n < 6) {
                char ch = tolower(*p);
                if (ch == 'x' && !(n == 1 && name[0] == 'e')) break;
                name[n++] = ch;
                p++;
            }
            name[n] = 0;
            if (n == 0) {  // a lone 'x' where a number belongs
                err = true;
                return 0;
            }
            if (!strcmp(name, "log") && p[0] == '2' && p[1] == '(') {
                strcpy(name, "log2");
                p++;
            }
            String s = name;
            if (s == "pi") return M_PI;
            if (s == "e") return M_E;
            if (s == "ans") return ans;
            double a = unary();  // function argument: sin30, sin(30), sqrt 2, sin -30
            if (s == "sqrt") return a < 0 ? (err = true, 0) : sqrt(a);
            if (s == "cbrt") return cbrt(a);
            if (s == "sin") return sin(toRad(a));
            if (s == "cos") return cos(toRad(a));
            if (s == "tan") return tan(toRad(a));
            if (s == "asin") return fromRad(asin(a));
            if (s == "acos") return fromRad(acos(a));
            if (s == "atan") return fromRad(atan(a));
            if (s == "ln") return a <= 0 ? (err = true, 0) : log(a);
            if (s == "log") return a <= 0 ? (err = true, 0) : log10(a);
            if (s == "log2") return a <= 0 ? (err = true, 0) : log2(a);
            if (s == "exp") return exp(a);
            if (s == "abs") return fabs(a);
            if (s == "round") return round(a);
            if (s == "floor") return floor(a);
            if (s == "ceil") return ceil(a);
            err = true;
            return 0;
        }
        err = true;
        return 0;
    }
};
}  // namespace

static bool evaluate(const String& text, double& out) {
    if (!text.length()) return false;
    Parser ps(text.c_str());
    out = ps.expr();
    ps.ws();
    if (*ps.p) ps.err = true;
    return !ps.err && !isnan(out) && !isinf(out);
}

static String fmtNum(double v) {
    if (fabs(v) < 1e-12) v = 0;
    char b[32];
    if (fabs(v) < 1e15 && v == floor(v)) snprintf(b, sizeof b, "%.0f", v);
    else snprintf(b, sizeof b, "%.10g", v);
    return b;
}

// ---------- tool ----------

static void calcEnter() {
    degMode = prefs().getBool("calc_deg", true);
    recall = -1;
}

static bool calcKey(const KeyEv& e) {
    if (e.esc || e.ch == '`') return false;
    if (e.tab) {
        degMode = !degMode;
        prefs().putBool("calc_deg", degMode);
    } else if (e.enter) {
        if (!input.length()) return true;
        double v;
        CalcLine l{input, "", false};
        if (evaluate(input, v)) {
            l.result = fmtNum(v);
            ans = v;
        } else {
            l.result = "Error";
            l.err = true;
        }
        hist.push_back(l);
        if (hist.size() > 30) hist.erase(hist.begin());
        input = "";
        recall = -1;
    } else if (e.del) {
        input = "";
    } else if (e.bksp) {
        if (input.length()) input.remove(input.length() - 1);
    } else if (e.up || e.down) {
        if (hist.empty()) return true;
        if (e.up) recall = recall < 0 ? hist.size() - 1 : max(0, recall - 1);
        else recall = recall < 0 ? -1 : recall + 1;
        if (recall >= (int)hist.size()) recall = -1;
        input = recall < 0 ? "" : hist[recall].expr;
    } else if (char c = typed(e)) {
        // An operator first continues from the last answer: "+5" means ans+5.
        if (!input.length() && !hist.empty() && strchr("+*/^%x!", c)) input = "ans";
        if (input.length() < 120) input += c;
    }
    return true;
}

static void calcDraw(M5Canvas& c) {
    c.fillScreen(BG);
    header(c, "Calculator", BLUE, String(degMode ? "DEG" : "RAD") + " (Tab)");
    const int boxY = 104;
    // history, newest at the bottom
    c.setTextDatum(top_right);
    int y = boxY - 3;
    for (int i = (int)hist.size() - 1; i >= 0 && y > HEADER_H + 14; i--) {
        const CalcLine& l = hist[i];
        y -= 14;
        c.setFont(UI_F_BOLD);
        c.setTextColor(l.err ? RED : (i == recall ? ORANGE : TEXT));
        String r = "= " + l.result;
        c.drawString(r, W - 6, y);
        int rw = c.textWidth(r) + 8;
        c.setFont(UI_F_SMALL);
        c.setTextColor(DIM);
        c.drawString(fit(l.expr, W - 12 - rw), W - 6 - rw, y + 2);
    }
    c.setTextDatum(top_left);
    if (hist.empty()) {
        c.setFont(UI_F_SMALL);
        c.setTextColor(FAINT);
        c.drawString("e.g.  12.5x4   2^10   sqrt(2)   sin30", 6, 26);
        c.drawString("      (3+4)/7   5!   ln(e)   pi*2^2", 6, 40);
        c.drawString("Start with + x / ^ to use the last answer", 6, 58);
        c.drawString("fn+; / fn+.  recall   Del clear   Esc exit", 6, 72);
    }
    // input line
    c.drawRoundRect(2, boxY, W - 4, 29, 4, BLUE);
    c.setFont(&fonts::FreeSans9pt7b);
    c.setTextColor(TEXT);
    String shown = input;
    while (shown.length() && c.textWidth(shown + "_") > W - 14) shown.remove(0, 1);
    c.drawString(shown, 8, boxY + 3);
    int cx = 8 + c.textWidth(shown);
    if ((millis() / 500) % 2 == 0) c.fillRect(cx + 1, boxY + 4, 2, 15, BLUE);
    // live preview
    double v;
    if (input.length() && evaluate(input, v)) {
        c.setFont(UI_F_SMALL);
        c.setTextColor(DIM);
        c.setTextDatum(bottom_right);
        c.drawString("= " + fmtNum(v), W - 7, boxY + 28);
        c.setTextDatum(top_left);
    }
}

static bool calcTick() {
    static uint32_t last = 0;
    uint32_t phase = millis() / 500;  // cursor blink
    if (phase != last) {
        last = phase;
        return true;
    }
    return false;
}

const Tool CALC = {"Calc", rgb(90, 170, 255), calcEnter, nullptr, calcKey, calcTick, calcDraw, nullptr};

}  // namespace tools
