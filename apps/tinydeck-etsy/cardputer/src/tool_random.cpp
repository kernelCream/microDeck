// Random: dice, coin flip and password generator, using the ESP32's hardware RNG.
#include "tool.h"

namespace tools {
using namespace ui;

enum RMode { R_DICE, R_COIN, R_PASS, R_COUNT };
static int rmode = R_DICE;

static uint32_t uniform(uint32_t n) {  // 0..n-1 without modulo bias
    uint32_t limit = UINT32_MAX - UINT32_MAX % n, r;
    do r = esp_random();
    while (r >= limit);
    return r % n;
}

// dice
static const int SIDES[] = {4, 6, 8, 10, 12, 20, 100};
static int sidesIdx = 1, diceN = 2;
static int dice[6] = {1, 1, 1, 1, 1, 1};
static uint32_t rollUntil = 0, nextFrame = 0;

// coin
static int coin = -1, heads = 0, tails = 0;
static uint32_t flipUntil = 0;

// password
static int passLen = 16, charset = 0;
static String pass;
static const char* SET_NAMES[3] = {"letters, digits, symbols", "letters and digits", "digits (PIN)"};

static void newPass() {
    // No look-alikes (0/O, 1/l/I) so it's easy to read off the screen
    static const char* sets[3] = {"ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789!@#$%^&*-_=+?",
                                  "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789", "0123456789"};
    const char* s = sets[charset];
    int n = strlen(s);
    pass = "";
    for (int i = 0; i < passLen; i++) pass += s[uniform(n)];
}

static void rollDice() {
    for (int i = 0; i < diceN; i++) dice[i] = 1 + uniform(SIDES[sidesIdx]);
}

static void rdEnter() {
    diceN = constrain(prefs().getInt("rd_dice", 2), 1, 6);
    sidesIdx = constrain(prefs().getInt("rd_sides", 1), 0, 6);
    passLen = constrain(prefs().getInt("rd_plen", 16), 4, 40);
    charset = constrain(prefs().getInt("rd_set", 0), 0, 2);
    if (!pass.length()) newPass();
}

static bool rdKey(const KeyEv& e) {
    if (isBack(e)) return false;
    char k = lower(e);
    if (e.tab || isLeft(e) || isRight(e)) {
        int d = isLeft(e) ? R_COUNT - 1 : 1;
        rmode = (rmode + d) % R_COUNT;
        return true;
    }
    bool go = e.enter || e.space;
    if (rmode == R_DICE) {
        if (e.ch >= '1' && e.ch <= '6') {
            diceN = e.ch - '0';
            prefs().putInt("rd_dice", diceN);
        } else if (k == 'd' || isUp(e) || isDown(e)) {
            sidesIdx = (sidesIdx + (isDown(e) ? 6 : 1)) % 7;
            prefs().putInt("rd_sides", sidesIdx);
        } else if (go) {
            rollUntil = millis() + 650;
            nextFrame = 0;
        }
    } else if (rmode == R_COIN) {
        if (go) flipUntil = millis() + 900;
        else if (k == 'r') heads = tails = 0;
    } else {
        if (isUp(e) && passLen < 40) passLen++;
        else if (isDown(e) && passLen > 4) passLen--;
        else if (k == 'c') charset = (charset + 1) % 3;
        else if (!go) return true;
        prefs().putInt("rd_plen", passLen);
        prefs().putInt("rd_set", charset);
        newPass();
    }
    return true;
}

static bool rdTick() {
    uint32_t now = millis();
    if (rollUntil && (int32_t)(now - nextFrame) >= 0) {
        rollDice();
        beep(900 + uniform(600), 8);
        nextFrame = now + 60;
        if ((int32_t)(now - rollUntil) >= 0) rollUntil = 0;
        return true;
    }
    if (flipUntil) {
        if ((int32_t)(now - flipUntil) >= 0) {
            flipUntil = 0;
            coin = uniform(2);
            (coin ? tails : heads)++;
            beep(1500, 40);
        }
        return true;
    }
    return false;
}

static void drawDie(M5Canvas& c, int x, int y, int s, int v, int sides, bool rolling) {
    uint16_t face = rolling ? PANEL : TEXT, pip = rolling ? DIM : BG;
    c.fillRoundRect(x, y, s, s, s / 6, face);
    if (sides == 6) {
        static const uint8_t pips[7][7][2] = {
            {},
            {{1, 1}},
            {{0, 0}, {2, 2}},
            {{0, 0}, {1, 1}, {2, 2}},
            {{0, 0}, {2, 0}, {0, 2}, {2, 2}},
            {{0, 0}, {2, 0}, {1, 1}, {0, 2}, {2, 2}},
            {{0, 0}, {2, 0}, {0, 1}, {2, 1}, {0, 2}, {2, 2}},
        };
        int r = max(2, s / 10);
        for (int i = 0; i < v; i++) {
            int px = x + s / 4 + pips[v][i][0] * s / 4, py = y + s / 4 + pips[v][i][1] * s / 4;
            c.fillCircle(px, py, r, pip);
        }
    } else {
        c.setFont(s > 34 ? &fonts::FreeSansBold18pt7b : &fonts::FreeSansBold12pt7b);
        c.setTextColor(pip);
        c.setTextDatum(middle_center);
        c.drawString(String(v), x + s / 2, y + s / 2 + 1);
        c.setTextDatum(top_left);
    }
}

static void drawDice(M5Canvas& c) {
    int sides = SIDES[sidesIdx];
    int s = diceN <= 3 ? 46 : 34;
    int perRow = diceN <= 3 ? diceN : 3;
    int rows = (diceN + perRow - 1) / perRow;
    int gap = 8;
    int total = 0;
    for (int i = 0; i < diceN; i++) {
        int row = i / perRow, col = i % perRow;
        int inRow = min(perRow, diceN - row * perRow);
        int rowW = inRow * s + (inRow - 1) * gap;
        int x = 8 + col * (s + gap) + (150 - rowW) / 2;
        int y = HEADER_H + 6 + row * (s + 6) + (rows == 1 ? 14 : 0);
        drawDie(c, x, y, s, dice[i], sides, rollUntil != 0);
        total += dice[i];
    }
    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    c.drawString(String(diceN) + "d" + String(sides), 172, 26);
    c.setFont(&fonts::FreeSansBold18pt7b);
    c.setTextColor(rollUntil ? DIM : AMBER);
    c.drawString(String(total), 172, 42);
    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    c.drawString("total", 172, 74);
    footer(c, "Space roll   1-6 dice   D sides (" + String(sides) + ")");
}

static void drawCoin(M5Canvas& c) {
    const int cx = 70, cy = 74, r = 40;
    if (flipUntil) {
        float ph = (millis() % 240) / 240.0f * 6.2832f;
        int rx = max(2, (int)(r * fabsf(cosf(ph))));
        c.fillEllipse(cx, cy, rx, r, AMBER);
        c.drawEllipse(cx, cy, rx, r, rgb(160, 110, 20));
    } else if (coin >= 0) {
        c.fillCircle(cx, cy, r, AMBER);
        c.drawCircle(cx, cy, r - 4, rgb(160, 110, 20));
        c.setFont(&fonts::FreeSansBold18pt7b);
        c.setTextColor(BG);
        c.setTextDatum(middle_center);
        c.drawString(coin ? "T" : "H", cx, cy + 1);
        c.setTextDatum(top_left);
        c.setFont(UI_F_BOLD);
        c.setTextColor(TEXT);
        c.drawString(coin ? "TAILS" : "HEADS", 130, 34);
    } else {
        c.drawCircle(cx, cy, r, AMBER);
    }
    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    c.drawString("Heads  " + String(heads), 130, 60);
    c.drawString("Tails  " + String(tails), 130, 74);
    footer(c, "Space flip   R reset count");
}

static void drawPass(M5Canvas& c) {
    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    c.drawString(String(passLen) + " characters, " + SET_NAMES[charset], 6, 22);
    // monospace, in groups of 4, wrapped
    c.setFont(&fonts::FreeMonoBold12pt7b);
    c.setTextColor(GREEN);
    int x = 6, y = 40;
    int cw = c.textWidth("W");
    for (int i = 0; i < (int)pass.length(); i++) {
        if (i && i % 4 == 0) x += cw / 2;
        if (x + cw > W - 4) {
            x = 6;
            y += 22;
        }
        char s[2] = {pass[i], 0};
        c.drawString(s, x, y);
        x += cw;
    }
    footer(c, "Space new   ; . length   C charset");
}

static void rdDraw(M5Canvas& c) {
    c.fillScreen(BG);
    static const char* titles[R_COUNT] = {"Dice", "Coin flip", "Password"};
    header(c, titles[rmode], rgb(230, 230, 120), "Tab: dice / coin / password");
    if (rmode == R_DICE) drawDice(c);
    else if (rmode == R_COIN) drawCoin(c);
    else drawPass(c);
}

const Tool RANDOM = {"Dice", rgb(230, 230, 120), rdEnter, nullptr, rdKey, rdTick, rdDraw, nullptr};

}  // namespace tools
