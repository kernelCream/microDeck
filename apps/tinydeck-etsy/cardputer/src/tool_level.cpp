// Level: bubble level when lying flat, inclinometer when standing on an edge.
#include <math.h>
#include "tool.h"

namespace tools {
using namespace ui;

static float ax = 0, ay = 0, az = 1;  // filtered accel, g
static bool imuOk = false, hold = false, sound = false;
static float zeroX = 0, zeroY = 0, zeroEdge = 0;
static int8_t flipX = 1, flipY = 1;
static uint32_t lastRead = 0, lastDraw = 0, lastTick = 0;

static const float RAD = 57.29578f;

static void lvEnter() {
    imuOk = M5.Imu.isEnabled();
    zeroX = prefs().getFloat("lv_zx", 0);
    zeroY = prefs().getFloat("lv_zy", 0);
    zeroEdge = prefs().getFloat("lv_ze", 0);
    flipX = prefs().getChar("lv_fx", 1);
    flipY = prefs().getChar("lv_fy", -1);
    hold = false;
}

static bool flat() { return fabsf(az) > 0.75f; }
static float angX() { return atan2f(ax, sqrtf(ay * ay + az * az)) * RAD * flipX - zeroX; }
static float angY() { return atan2f(ay, sqrtf(ax * ax + az * az)) * RAD * flipY - zeroY; }
// Standing on an edge: rotation in the screen plane, relative to the nearest 90 degrees.
static float edgeRaw() { return atan2f(ax * flipX, ay * flipY) * RAD; }
static float edgeDev() {
    float a = edgeRaw() - zeroEdge;
    a -= roundf(a / 90.0f) * 90.0f;
    return a;
}

static bool lvKey(const KeyEv& e) {
    if (isBack(e)) return false;
    char k = lower(e);
    if (e.enter) {
        if (flat()) {
            zeroX += angX();
            zeroY += angY();
            prefs().putFloat("lv_zx", zeroX);
            prefs().putFloat("lv_zy", zeroY);
        } else {
            zeroEdge += edgeDev();
            prefs().putFloat("lv_ze", zeroEdge);
        }
        flash("Zeroed here", GREEN, 1200);
    } else if (k == 'c') {
        zeroX = zeroY = zeroEdge = 0;
        prefs().putFloat("lv_zx", 0);
        prefs().putFloat("lv_zy", 0);
        prefs().putFloat("lv_ze", 0);
        flash("Calibration cleared", TEXT, 1200);
    } else if (k == 'x') {
        flipX = -flipX;
        prefs().putChar("lv_fx", flipX);
        zeroX = -zeroX;
    } else if (k == 'y') {
        flipY = -flipY;
        prefs().putChar("lv_fy", flipY);
        zeroY = -zeroY;
    } else if (k == 's') {
        sound = !sound;
        flash(sound ? "Beep when level: on" : "Beep when level: off", TEXT, 1200);
    } else if (e.space) {
        hold = !hold;
    }
    return true;
}

static bool lvTick() {
    uint32_t now = millis();
    if (imuOk && !hold && now - lastRead >= 10) {
        lastRead = now;
        M5.Imu.update();
        float x, y, z;
        if (M5.Imu.getAccel(&x, &y, &z)) {
            const float k = 0.12f;
            ax += (x - ax) * k;
            ay += (y - ay) * k;
            az += (z - az) * k;
        }
    }
    if (sound && !hold && now - lastTick > 500) {
        float err = flat() ? sqrtf(angX() * angX() + angY() * angY()) : fabsf(edgeDev());
        if (err < 0.3f) {
            beep(2200, 25);
            lastTick = now;
        }
    }
    if (now - lastDraw >= 40) {
        lastDraw = now;
        return true;
    }
    return false;
}

static String deg(float a) {
    char b[16];
    snprintf(b, sizeof b, "%+.1f\xC2\xB0", fabsf(a) < 0.05f ? 0.0f : a);
    return b;
}

static void drawFlat(M5Canvas& c) {
    float x = angX(), y = angY();
    float tilt = sqrtf(x * x + y * y);
    const int cx = 64, cy = 76, R = 54;
    c.fillCircle(cx, cy, R, rgb(20, 34, 24));
    c.drawCircle(cx, cy, R, FAINT);
    c.drawCircle(cx, cy, R * 2 / 3, PANEL);
    c.drawCircle(cx, cy, R / 3, PANEL);
    c.drawFastHLine(cx - R, cy, 2 * R, PANEL);
    c.drawFastVLine(cx, cy - R, 2 * R, PANEL);
    c.drawCircle(cx, cy, 9, DIM);  // target: within ~1 degree
    // 5 px per degree, clamped to the rim
    float bx = x * 5, by = y * 5, d = sqrtf(bx * bx + by * by);
    if (d > R - 8) {
        bx *= (R - 8) / d;
        by *= (R - 8) / d;
    }
    uint16_t col = tilt < 0.5f ? GREEN : tilt < 2 ? AMBER : RED;
    c.fillCircle(cx + (int)bx, cy + (int)by, 7, col);
    c.fillCircle(cx + (int)bx - 2, cy + (int)by - 2, 2, TEXT);

    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    c.drawString("X", 132, 26);
    c.drawString("Y", 132, 50);
    c.setFont(&fonts::FreeSansBold12pt7b);
    c.setTextColor(TEXT);
    c.drawString(deg(x), 144, 20);
    c.drawString(deg(y), 144, 44);
    c.setFont(UI_F_BOLD);
    c.setTextColor(col);
    c.drawString(tilt < 0.5f ? "LEVEL" : "tilt " + String(tilt, 1) + "\xC2\xB0", 132, 76);
}

static void drawEdge(M5Canvas& c) {
    float dev = edgeDev();
    float a = (edgeRaw() - zeroEdge) / RAD;
    const int cx = 70, cy = 76, L = 60;
    c.drawCircle(cx, cy, 50, PANEL);
    c.drawFastHLine(cx - L, cy, 2 * L, FAINT);  // the true horizon
    uint16_t col = fabsf(dev) < 0.3f ? GREEN : fabsf(dev) < 2 ? AMBER : RED;
    // the device's own horizontal, rotated by the measured angle
    float ca = cosf(-dev / RAD), sa = sinf(-dev / RAD);
    for (int t = -1; t <= 1; t++)
        c.drawLine(cx - L * ca, cy - L * sa + t, cx + L * ca, cy + L * sa + t, col);
    c.fillCircle(cx, cy, 3, col);
    (void)a;

    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    c.drawString("off level", 144, 24);
    c.setFont(&fonts::FreeSansBold18pt7b);
    c.setTextColor(col);
    c.drawString(deg(dev), 140, 38);
    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    float abs360 = fmodf(edgeRaw() - zeroEdge + 360.0f, 360.0f);
    c.drawString("angle " + String(abs360, 1) + "\xC2\xB0", 144, 80);
}

static void lvDraw(M5Canvas& c) {
    c.fillScreen(BG);
    header(c, "Level", GREEN, hold ? "HOLD" : (flat() ? "flat" : "on edge"));
    if (!imuOk) {
        drawCentered("Motion sensor not found", 60, UI_F_BODY, RED);
        return;
    }
    if (flat()) drawFlat(c);
    else drawEdge(c);
    footer(c, "Enter zero  C clear  X/Y flip  S beep  Spc hold");
}

static bool lvAwake() { return true; }

const Tool LEVEL = {"Level", rgb(80, 210, 120), lvEnter, nullptr, lvKey, lvTick, lvDraw, lvAwake};

}  // namespace tools
