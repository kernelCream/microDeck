// Tools menu: a 3x3 grid of offline tools, plus helpers shared by them.
#include "tools.h"
#include "tool.h"

namespace tools {

using namespace ui;

static const Tool* const LIST[] = {&LEVEL, &CALC, &NOTES, &TIMER, &WIFI, &SOUND, &IRREMOTE, &RANDOM, &LIGHT};
static const int COUNT = sizeof(LIST) / sizeof(LIST[0]);
static const int COLS = 3;

static int sel = 0;
static const Tool* open = nullptr;
static Screen returnTo = Screen::List;
static Preferences nvs;
static bool wakeFlag = false;
bool micActive = false;

int count() { return COUNT; }
const char* name(int i) { return i >= 0 && i < COUNT ? LIST[i]->name : ""; }
int selected() { return sel; }
const char* openName() { return open ? open->name : nullptr; }

// ---------- helpers ----------

char typed(const KeyEv& e) {
    if (e.space) return ' ';
    if (e.ch >= 32 && e.ch < 127) return e.ch;
    return 0;
}
char lower(const KeyEv& e) { return tolower(e.ch); }
bool isBack(const KeyEv& e) { return e.esc || e.back || e.ch == '`'; }
bool isUp(const KeyEv& e) { return e.up || e.ch == ';'; }
bool isDown(const KeyEv& e) { return e.down || e.ch == '.'; }
bool isLeft(const KeyEv& e) { return e.left || e.ch == ','; }
bool isRight(const KeyEv& e) { return e.right || e.ch == '/'; }

void beep(uint16_t freq, uint32_t ms) {
    if (!micActive) M5Cardputer.Speaker.tone(freq, ms);
}

Preferences& prefs() { return nvs; }

void header(M5Canvas& c, const String& title, uint16_t color, const String& hint) {
    c.fillRect(0, 0, W, HEADER_H, PANEL);
    c.fillRect(0, 0, 3, HEADER_H, color);
    int right = W - 4;
    if (hint.length()) {
        c.setFont(UI_F_SMALL);
        c.setTextColor(DIM);
        c.setTextDatum(top_right);
        c.drawString(hint, right, 3);
        right -= c.textWidth(hint) + 6;
        c.setTextDatum(top_left);
    }
    c.setFont(UI_F_BOLD);
    c.setTextColor(TEXT);
    c.drawString(fit(title, right - 8), 8, 2);
}

void footer(M5Canvas& c, const String& text) {
    c.setFont(UI_F_SMALL);
    c.setTextColor(FAINT);
    c.setTextDatum(bottom_left);
    c.drawString(fit(text, W - 8), 4, H - 1);
    c.setTextDatum(top_left);
}

void flash(const String& msg, uint16_t color, uint32_t ms) {
    app.toast = msg;
    app.toastColor = color;
    app.toastUntil = millis() + ms;
}

// ---------- menu icons (20x20, drawn at x,y) ----------

static void icon(M5Canvas& c, int i, int x, int y, uint16_t col, uint16_t bg) {
    switch (i) {
        case 0:  // level: vial with bubble
            c.drawRoundRect(x, y + 6, 20, 9, 4, col);
            c.fillCircle(x + 10, y + 10, 2, col);
            c.drawFastVLine(x + 6, y + 7, 7, col);
            c.drawFastVLine(x + 14, y + 7, 7, col);
            break;
        case 1:  // calculator
            c.drawRoundRect(x + 3, y, 14, 20, 2, col);
            c.fillRect(x + 5, y + 2, 10, 4, col);
            for (int r = 0; r < 3; r++)
                for (int k = 0; k < 3; k++) c.fillRect(x + 5 + k * 4, y + 8 + r * 4, 2, 2, col);
            break;
        case 2:  // notes
            c.drawRect(x + 3, y, 14, 20, col);
            for (int r = 0; r < 4; r++) c.drawFastHLine(x + 6, y + 4 + r * 4, 8, col);
            break;
        case 3:  // timer
            c.drawCircle(x + 10, y + 11, 8, col);
            c.drawFastHLine(x + 8, y, 5, col);
            c.drawLine(x + 10, y + 11, x + 10, y + 6, col);
            c.drawLine(x + 10, y + 11, x + 14, y + 11, col);
            break;
        case 4:  // wifi
            for (int r = 3; r >= 1; r--) {
                c.fillArc(x + 10, y + 17, r * 5 + 1, r * 5 - 1, 225, 315, col);
            }
            c.fillCircle(x + 10, y + 17, 2, col);
            break;
        case 5:  // sound: level bars
            for (int k = 0; k < 5; k++) {
                static const int hs[5] = {6, 12, 18, 10, 4};
                int h = hs[k];
                c.fillRect(x + 1 + k * 4, y + 19 - h, 3, h, col);
            }
            break;
        case 6:  // remote
            c.drawRoundRect(x + 5, y, 10, 20, 3, col);
            c.fillCircle(x + 10, y + 4, 2, col);
            for (int r = 0; r < 3; r++) c.fillRect(x + 7, y + 9 + r * 3, 6, 1, col);
            break;
        case 7:  // die
            c.drawRoundRect(x + 1, y + 1, 18, 18, 3, col);
            c.fillCircle(x + 6, y + 6, 1, col);
            c.fillCircle(x + 10, y + 10, 1, col);
            c.fillCircle(x + 14, y + 14, 1, col);
            break;
        case 8:  // light bulb
            c.fillCircle(x + 10, y + 8, 7, col);
            c.fillRect(x + 7, y + 14, 6, 5, col);
            c.drawFastHLine(x + 7, y + 16, 6, bg);
            break;
    }
}

static void drawMenu(M5Canvas& c) {
    c.fillScreen(BG);
    c.fillRect(0, 0, W, HEADER_H, PANEL);
    int end = drawStatusRight(W - 3);
    c.setFont(UI_F_BOLD);
    c.setTextColor(ORANGE);
    c.drawString("Tools", 5, 2);
    c.setFont(UI_F_SMALL);
    c.setTextColor(FAINT);
    String hint = "1-9  Esc: back";
    if (c.textWidth(hint) + 50 < end) c.drawString(hint, 46, 3);

    const int tw = 77, th = 38;
    for (int i = 0; i < COUNT; i++) {
        int col = i % COLS, row = i / COLS;
        int x = 2 + col * (tw + 2), y = HEADER_H + 1 + row * (th + 1);
        const Tool& t = *LIST[i];
        bool s = i == sel;
        if (s) c.fillRoundRect(x, y, tw, th, 4, t.color);
        else c.drawRoundRect(x, y, tw, th, 4, PANEL);
        uint16_t fg = s ? BG : t.color;
        icon(c, i, x + 6, y + 9, fg, s ? t.color : BG);
        c.setFont(UI_F_BOLD);
        c.setTextColor(s ? BG : TEXT);
        c.drawString(t.name, x + 31, y + 7);
        c.setFont(UI_F_SMALL);
        c.setTextColor(s ? BG : FAINT);
        c.drawString(String(i + 1), x + 31, y + 22);
    }
}

// ---------- public ----------

void begin() { nvs.begin("tools", false); }

void openMenu(Screen ret) {
    if (ret != Screen::Tools && ret != Screen::Tool) returnTo = ret;
    app.screen = Screen::Tools;
}

static void launch(int i) {
    sel = i;
    open = LIST[i];
    app.screen = Screen::Tool;
    if (open->enter) open->enter();
}

static void closeTool() {
    if (open && open->leave) open->leave();
    open = nullptr;
    app.screen = Screen::Tools;
}

void key(const KeyEv& e) {
    if (app.screen == Screen::Tool && open) {
        if (!open->key(e)) closeTool();
        return;
    }
    if (isBack(e)) {
        app.screen = returnTo;
        return;
    }
    if (e.ch >= '1' && e.ch <= '0' + COUNT) return launch(e.ch - '1');
    if (e.enter || e.space) return launch(sel);
    if (isLeft(e)) sel = (sel + COUNT - 1) % COUNT;
    else if (isRight(e) || e.tab) sel = (sel + 1) % COUNT;
    else if (isUp(e)) sel = (sel + COUNT - COLS) % COUNT;
    else if (isDown(e)) sel = (sel + COLS) % COUNT;
}

void draw() {
    M5Canvas& c = gfx();
    if (app.screen == Screen::Tool && open) open->draw(c);
    else drawMenu(c);
}

bool tick() {
    bool was = timerRinging();
    timerBackground();
    if (!was && timerRinging()) {
        wakeFlag = true;
        if (open != &TIMER) flash("Timer done!  Press any key", AMBER, 60000);
    }
    bool redraw = !was && timerRinging();
    if (app.screen == Screen::Tool && open && open->tick && open->tick()) redraw = true;
    return redraw;
}

bool keepAwake() {
    if (timerRinging()) return true;
    return app.screen == Screen::Tool && open && open->awake && open->awake();
}

bool wantsWake() {
    bool w = wakeFlag;
    wakeFlag = false;
    return w;
}

bool dismissAlarm() {
    if (!timerRinging()) return false;
    timerSilence();
    app.toastUntil = 0;
    return true;
}

}  // namespace tools
