// Timer: stopwatch with laps, and a countdown that keeps running (and rings)
// after you leave the tool.
#include <vector>
#include "tool.h"

namespace tools {
using namespace ui;

static bool countdownMode = false;

// stopwatch
static bool swRun = false;
static uint32_t swStart = 0, swAcc = 0;
static std::vector<uint32_t> laps;

// countdown
static String entry;  // digits typed, microwave style: "130" = 1:30
static uint32_t cdTotal = 0, cdEnd = 0, cdLeft = 0;
static bool cdRun = false, cdPaused = false, ringing = false;
static uint32_t ringStart = 0, ringNext = 0;
static int ringStep = 0;

static uint32_t swNow() { return swAcc + (swRun ? millis() - swStart : 0); }

static uint32_t entryMs() {
    String d = entry;
    while (d.length() < 6) d = "0" + d;
    uint32_t h = d.substring(0, 2).toInt(), m = d.substring(2, 4).toInt(), s = d.substring(4, 6).toInt();
    return ((h * 60 + m) * 60 + s) * 1000UL;
}

static String fmtMs(uint32_t ms, bool centis) {
    uint32_t cs = (ms / 10) % 100, s = ms / 1000;
    uint32_t h = s / 3600, m = (s / 60) % 60;
    s %= 60;
    char b[20];
    if (h) snprintf(b, sizeof b, "%lu:%02lu:%02lu", (unsigned long)h, (unsigned long)m, (unsigned long)s);
    else if (centis) snprintf(b, sizeof b, "%02lu:%02lu.%02lu", (unsigned long)m, (unsigned long)s, (unsigned long)cs);
    else snprintf(b, sizeof b, "%02lu:%02lu", (unsigned long)m, (unsigned long)s);
    return b;
}

// ---------- background countdown ----------

bool timerRunning() { return cdRun && !cdPaused; }
bool timerRinging() { return ringing; }

void timerSilence() {
    ringing = false;
    cdRun = false;
    cdLeft = 0;
}

void timerBackground() {
    uint32_t now = millis();
    if (cdRun && !cdPaused && (int32_t)(now - cdEnd) >= 0) {
        cdRun = false;
        cdLeft = 0;
        ringing = true;
        ringStart = ringNext = now;
        ringStep = 0;
    }
    if (ringing) {
        if (now - ringStart > 60000) {  // give up after a minute
            ringing = false;
            app.toastUntil = 0;
            return;
        }
        if ((int32_t)(now - ringNext) >= 0) {
            beep(ringStep % 2 ? 1760 : 2350, 110);
            ringStep++;
            ringNext = now + (ringStep % 4 == 0 ? 700 : 160);
        }
    }
}

// ---------- tool ----------

static void tmEnter() {
    if (!entry.length() && !cdRun) {
        entry = prefs().getString("tm_last", "500");  // 5:00
    }
}

static bool tmKey(const KeyEv& e) {
    if (e.esc || e.ch == '`') return false;
    char k = lower(e);
    if (e.tab || isLeft(e) || isRight(e)) {
        countdownMode = !countdownMode;
        return true;
    }
    if (!countdownMode) {
        if (e.back && !swRun && !swNow()) return false;
        if (e.enter || e.space) {
            if (swRun) {
                swAcc += millis() - swStart;
                swRun = false;
            } else {
                swStart = millis();
                swRun = true;
            }
        } else if (k == 'l' && swRun) {
            laps.push_back(swNow());
            if (laps.size() > 99) laps.erase(laps.begin());
        } else if ((k == 'r' || e.back) && !swRun) {
            swAcc = 0;
            laps.clear();
        }
        return true;
    }
    // countdown
    if (cdRun) {
        if (e.enter || e.space) {
            if (cdPaused) {
                cdEnd = millis() + cdLeft;
                cdPaused = false;
            } else {
                cdLeft = cdEnd - millis();
                cdPaused = true;
            }
        } else if (k == 'r' || e.back) {
            cdRun = cdPaused = false;
        }
        return true;
    }
    if (e.ch >= '0' && e.ch <= '9') {
        if (entry.length() < 6) entry += e.ch;
        while (entry.length() > 1 && entry[0] == '0') entry.remove(0, 1);
    } else if (e.back) {
        if (!entry.length()) return false;
        entry.remove(entry.length() - 1);
    } else if (isUp(e) || isDown(e)) {
        int32_t ms = entryMs() + (isUp(e) ? 60000 : -60000);
        uint32_t s = max(0L, (long)ms / 1000);
        char b[8];
        snprintf(b, sizeof b, "%lu%02lu%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60),
                 (unsigned long)(s % 60));
        entry = b;
        while (entry.length() > 1 && entry[0] == '0') entry.remove(0, 1);
    } else if ((e.enter || e.space) && entryMs() > 0) {
        cdTotal = entryMs();
        cdEnd = millis() + cdTotal;
        cdRun = true;
        cdPaused = false;
        prefs().putString("tm_last", entry);
    } else if (k == 'r') {
        entry = "";
    }
    return true;
}

static void bigTime(M5Canvas& c, const String& t, int y, uint16_t col) {
    c.setFont(&fonts::Font7);
    c.setTextSize(1);
    int w = c.textWidth(t);
    float s = w > W - 12 ? (float)(W - 12) / w : 1.0f;
    c.setTextSize(s);
    c.setTextColor(col);
    c.setTextDatum(top_center);
    c.drawString(t, W / 2, y);
    c.setTextDatum(top_left);
    c.setTextSize(1);
}

static void tabs(M5Canvas& c) {
    c.setFont(UI_F_SMALL);
    const char* names[2] = {"Stopwatch", "Countdown"};
    int x = 60;
    for (int i = 0; i < 2; i++) {
        int w = c.textWidth(names[i]) + 8;
        bool a = countdownMode == (i == 1);
        if (a) c.fillRoundRect(x, 2, w, 12, 3, PURPLE);
        c.setTextColor(a ? BG : DIM);
        c.drawString(names[i], x + 4, 3);
        x += w + 4;
    }
}

static void tmDraw(M5Canvas& c) {
    c.fillScreen(BG);
    header(c, "Timer", PURPLE);
    tabs(c);
    if (!countdownMode) {
        uint32_t t = swNow();
        bigTime(c, fmtMs(t, true), 24, swRun ? TEXT : (t ? AMBER : DIM));
        c.setFont(UI_F_SMALL);
        int y = 80;
        for (int i = (int)laps.size() - 1; i >= 0 && y < H - 12; i--, y += 11) {
            uint32_t split = laps[i] - (i ? laps[i - 1] : 0);
            c.setTextColor(DIM);
            c.drawString("Lap " + String(i + 1), 8, y);
            c.setTextColor(TEXT);
            c.drawString(fmtMs(laps[i], true), 60, y);
            c.setTextColor(FAINT);
            c.drawString("+" + fmtMs(split, true), 140, y);
        }
        footer(c, swRun ? "Space stop   L lap" : (t ? "Space resume   R reset" : "Space start   Tab countdown"));
        return;
    }
    if (ringing) {
        bool on = (millis() / 250) % 2;
        if (on) c.fillRect(0, HEADER_H, W, H - HEADER_H, AMBER);
        bigTime(c, "00:00", 28, on ? BG : AMBER);
        drawCentered("Time's up!  Press any key", 96, UI_F_BOLD, on ? BG : TEXT);
        return;
    }
    if (cdRun) {
        uint32_t left = cdPaused ? cdLeft : (uint32_t)max(0L, (long)(cdEnd - millis()));
        bigTime(c, fmtMs(left + 999, false), 24, cdPaused ? AMBER : TEXT);
        int bw = W - 20;
        int fill = cdTotal ? bw * (cdTotal - left) / cdTotal : 0;
        c.fillRoundRect(10, 86, bw, 8, 3, PANEL);
        c.fillRoundRect(10, 86, max(4, fill), 8, 3, PURPLE);
        c.setFont(UI_F_SMALL);
        c.setTextColor(DIM);
        c.drawString("of " + fmtMs(cdTotal, false), 10, 98);
        footer(c, cdPaused ? "Space resume   R cancel" : "Space pause   R cancel   rings even if you leave");
        return;
    }
    bigTime(c, fmtMs(entryMs(), false), 24, entry.length() ? TEXT : DIM);
    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    c.drawString("Type digits: 130 = 1:30, 10000 = 1 hour", 8, 86);
    c.drawString("; / .  add or remove a minute", 8, 98);
    footer(c, "Space start   Del erase   R clear");
}

static bool tmTick() {
    static uint32_t last = 0;
    uint32_t now = millis();
    uint32_t every = (!countdownMode && swRun) ? 30 : 200;
    if (now - last >= every) {
        last = now;
        return true;
    }
    return false;
}

static bool tmAwake() { return swRun || ringing; }

const Tool TIMER = {"Timer", rgb(195, 130, 255), tmEnter, nullptr, tmKey, tmTick, tmDraw, tmAwake};

}  // namespace tools
