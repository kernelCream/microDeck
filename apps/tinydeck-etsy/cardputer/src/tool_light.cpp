// Flashlight: the whole screen at full brightness, in a few colors, with an
// SOS blinker.
#include "config.h"
#include "tool.h"

namespace tools {
using namespace ui;

static const uint16_t COLORS[] = {rgb(255, 255, 255), rgb(255, 214, 150), rgb(255, 0, 0), rgb(0, 255, 60),
                                  rgb(40, 90, 255)};
static const char* COLOR_NAMES[] = {"white", "warm", "red (night vision)", "green", "blue"};
static const int NCOL = 5;
static const uint8_t LEVELS[] = {40, 110, 180, 255};
static int colorIdx = 0, levelIdx = 3;
static bool sos = false;
static uint32_t enteredAt = 0, sosStart = 0;

// SOS in Morse: ... --- ...   (unit = 200 ms)
static const char* SOS = "1010100011101110111000101010000000";

static bool lightOn() {
    if (!sos) return true;
    uint32_t unit = (millis() - sosStart) / 200;
    return SOS[unit % strlen(SOS)] == '1';
}

static void ltEnter() {
    enteredAt = millis();
    sos = false;
    setBrightness(LEVELS[levelIdx]);
}

static void ltLeave() { setBrightness(cfg.brightness); }

static bool ltKey(const KeyEv& e) {
    if (isBack(e)) return false;
    char k = lower(e);
    if (isLeft(e)) colorIdx = (colorIdx + NCOL - 1) % NCOL;
    else if (isRight(e) || e.tab || e.enter) colorIdx = (colorIdx + 1) % NCOL;
    else if (isUp(e) && levelIdx < 3) levelIdx++;
    else if (isDown(e) && levelIdx > 0) levelIdx--;
    else if (k == 's') {
        sos = !sos;
        sosStart = millis();
    }
    setBrightness(LEVELS[levelIdx]);
    enteredAt = millis();  // show the hint again briefly
    return true;
}

static bool ltTick() {
    static bool was = true, hint = true;
    bool on = lightOn();
    bool h = millis() - enteredAt < 2500;
    if (on != was || h != hint) {
        was = on;
        hint = h;
        return true;
    }
    return false;
}

static void ltDraw(M5Canvas& c) {
    c.fillScreen(lightOn() ? COLORS[colorIdx] : rgb(0, 0, 0));
    if (millis() - enteredAt < 2500) {
        c.fillRoundRect(10, H - 34, W - 20, 28, 5, rgb(0, 0, 0));
        c.setFont(UI_F_SMALL);
        c.setTextColor(DIM);
        c.setTextDatum(top_center);
        c.drawString(String(COLOR_NAMES[colorIdx]) + "   " + String(LEVELS[levelIdx] * 100 / 255) + "%" +
                         (sos ? "   SOS" : ""),
                     W / 2, H - 31);
        c.drawString(", / color   ; . brightness   S SOS   Esc", W / 2, H - 19);
        c.setTextDatum(top_left);
    }
}

static bool ltAwake() { return true; }

const Tool LIGHT = {"Light", rgb(255, 255, 255), ltEnter, ltLeave, ltKey, ltTick, ltDraw, ltAwake};

}  // namespace tools
