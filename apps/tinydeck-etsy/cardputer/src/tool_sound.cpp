// Sound: a level meter and a chromatic / guitar tuner, using the built-in mic.
// The mic and speaker share the I2S bus, so the speaker is off while this is open.
#include <math.h>
#include "tool.h"

namespace tools {
using namespace ui;

static const uint32_t RATE = 16000;
static const int N_TUNER = 2048, N_METER = 512;
// Allocated only while the tool is open (16 KB; the HTTPS syncs want the heap).
static int16_t* buf = nullptr;
static float* work = nullptr;
static float* nsdf = nullptr;
static bool pending = false, tunerMode = false;
static int pendingN = 0;

// meter
static float level = -90, peak = -90, peakHold = -90;
static uint32_t peakAt = 0;
static int8_t hist[118];  // level history, dBFS + 100
static int histLen = 0;

// tuner
static float freq = 0, cents = 0, shownCents = 0;
static int note = -1;
static uint32_t heardAt = 0;
static float a4 = 440;

static const char* NAMES[12] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
// Standard guitar strings (MIDI numbers): E2 A2 D3 G3 B3 E4
static const int GUITAR[6] = {40, 45, 50, 55, 59, 64};
static const char* GUITAR_NAMES[6] = {"6 E", "5 A", "4 D", "3 G", "2 B", "1 E"};

static void sndEnter() {
    if (!buf) buf = (int16_t*)malloc(N_TUNER * sizeof(int16_t));
    if (!work) work = (float*)malloc(N_TUNER * sizeof(float));
    if (!nsdf) nsdf = (float*)malloc(N_TUNER / 2 * sizeof(float));
    M5Cardputer.Speaker.end();
    micActive = true;
    M5Cardputer.Mic.begin();
    pending = false;
    histLen = 0;
    level = peak = peakHold = -90;
    note = -1;
    a4 = prefs().getFloat("snd_a4", 440);
    tunerMode = prefs().getBool("snd_tuner", false);
}

static void sndLeave() {
    M5Cardputer.Mic.end();
    micActive = false;
    M5Cardputer.Speaker.begin();
    pending = false;
    free(buf);
    free(work);
    free(nsdf);
    buf = nullptr;
    work = nullptr;
    nsdf = nullptr;
}

static bool sndKey(const KeyEv& e) {
    if (isBack(e)) return false;
    if (e.tab || isLeft(e) || isRight(e)) {
        tunerMode = !tunerMode;
        prefs().putBool("snd_tuner", tunerMode);
        note = -1;
    } else if (tunerMode && (isUp(e) || isDown(e))) {
        a4 = constrain(a4 + (isUp(e) ? 1 : -1), 415, 466);
        prefs().putFloat("snd_a4", a4);
    } else if (!tunerMode && lower(e) == 'r') {
        peakHold = -90;
    }
    return true;
}

// Removes DC and returns RMS in dBFS.
static float analyzeLevel(int n) {
    double mean = 0;
    for (int i = 0; i < n; i++) mean += buf[i];
    mean /= n;
    double sum = 0;
    float pk = 0;
    for (int i = 0; i < n; i++) {
        float v = buf[i] - mean;
        work[i] = v;
        sum += v * v;
        pk = max(pk, fabsf(v));
    }
    float rms = sqrt(sum / n);
    peak = 20 * log10f(max(pk, 1.0f) / 32768.0f);
    return 20 * log10f(max(rms, 0.5f) / 32768.0f);
}

// McLeod pitch method on work[]: returns Hz or 0.
static float detectPitch(int n) {
    const int win = n / 2;
    const int minLag = RATE / 1100, maxLag = min(RATE / 60, (uint32_t)(n - win - 1));
    double e0 = 0;
    for (int i = 0; i < win; i++) e0 += work[i] * work[i];
    double e1 = 0;
    for (int i = 0; i < win; i++) e1 += work[i + minLag] * work[i + minLag];
    for (int t = minLag; t <= maxLag; t++) {
        double r = 0;
        const float* a = work;
        const float* b = work + t;
        for (int i = 0; i < win; i++) r += a[i] * b[i];
        double m = e0 + e1;
        nsdf[t] = m > 0 ? 2 * r / m : 0;
        // slide the second window's energy to lag t+1
        e1 += work[t + win] * work[t + win] - work[t] * work[t];
    }
    // highest peak overall, then the first peak close to it
    float best = 0;
    int t = minLag;
    while (t <= maxLag && nsdf[t] > 0) t++;  // skip the lag-0 lobe
    int firstPos = t;
    for (; t < maxLag; t++)
        if (nsdf[t] > nsdf[t - 1] && nsdf[t] >= nsdf[t + 1]) best = max(best, nsdf[t]);
    if (best < 0.6f) return 0;
    for (t = firstPos; t < maxLag; t++) {
        if (nsdf[t] > nsdf[t - 1] && nsdf[t] >= nsdf[t + 1] && nsdf[t] >= 0.9f * best) {
            float y0 = nsdf[t - 1], y1 = nsdf[t], y2 = nsdf[t + 1];
            float d = y0 - 2 * y1 + y2;
            float shift = d != 0 ? 0.5f * (y0 - y2) / d : 0;
            return RATE / (t + shift);
        }
    }
    return 0;
}

static bool sndTick() {
    if (!buf || !work || !nsdf) return false;
    if (!pending) {
        pendingN = tunerMode ? N_TUNER : N_METER;
        pending = M5Cardputer.Mic.record(buf, pendingN, RATE);
        return false;
    }
    if (M5Cardputer.Mic.isRecording()) return false;
    pending = false;
    int n = pendingN;
    float db = analyzeLevel(n);
    uint32_t now = millis();
    level = db > level ? db : level * 0.7f + db * 0.3f;  // fast attack, slower release
    if (peak > peakHold || now - peakAt > 3000) {
        peakHold = peak;
        peakAt = now;
    }
    int8_t v = constrain((int)level + 100, 0, 100);
    if (histLen < (int)sizeof hist) hist[histLen++] = v;
    else {
        memmove(hist, hist + 1, sizeof hist - 1);
        hist[sizeof hist - 1] = v;
    }
    if (tunerMode && n == N_TUNER) {
        float f = db > -55 ? detectPitch(n) : 0;
        if (f > 0) {
            float midi = 69 + 12 * log2f(f / a4);
            int nn = (int)roundf(midi);
            float c = (midi - nn) * 100;
            if (nn != note) shownCents = c;
            note = nn;
            freq = f;
            cents = c;
            shownCents = shownCents * 0.6f + c * 0.4f;
            heardAt = now;
        }
    }
    return true;
}

static void drawMeter(M5Canvas& c) {
    float lv = level;
    uint16_t col = lv > -12 ? RED : lv > -30 ? AMBER : GREEN;
    c.setFont(&fonts::FreeSansBold18pt7b);
    c.setTextColor(col);
    String num = String((int)roundf(lv));
    c.drawString(num, 8, 24);
    int nw = c.textWidth(num);
    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    c.drawString("dBFS", 12 + nw, 40);
    const char* desc = lv > -12 ? "very loud" : lv > -25 ? "loud" : lv > -40 ? "talking" : lv > -55 ? "quiet" : "silent";
    c.setFont(UI_F_BOLD);
    c.setTextColor(TEXT);
    c.drawString(desc, 130, 26);
    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    c.drawString("peak " + String((int)roundf(peakHold)), 130, 42);
    // bar -90..0
    int bw = W - 16;
    c.fillRoundRect(8, 60, bw, 9, 3, PANEL);
    int fill = constrain((int)((lv + 90) * bw / 90), 0, bw);
    c.fillRoundRect(8, 60, max(3, fill), 9, 3, col);
    int px = 8 + constrain((int)((peakHold + 90) * bw / 90), 0, bw - 2);
    c.fillRect(px, 58, 2, 13, TEXT);
    // history
    const int gy = 74, gh = 46;
    for (int i = 0; i < histLen; i++) {
        int h = max(0, (hist[i] - 10)) * gh / 90;
        c.drawFastVLine(4 + i * 2, gy + gh - h, h, hist[i] > 88 ? RED : hist[i] > 70 ? AMBER : GREEN);
    }
    footer(c, "Relative level, not a calibrated SPL meter   R peak");
}

static void drawTuner(M5Canvas& c) {
    bool live = note >= 0 && millis() - heardAt < 1500;
    // cents scale
    const int cx = W / 2, y = 82;
    for (int k = -50; k <= 50; k += 10) {
        int x = cx + k * 2;
        int h = k == 0 ? 14 : (k % 50 == 0 ? 10 : 6);
        c.drawFastVLine(x, y - h / 2, h, k == 0 ? GREEN : FAINT);
    }
    if (!live) {
        drawCentered("Play a note", 34, UI_F_BOLD, DIM);
        footer(c, "A4 = " + String((int)a4) + " Hz (; / . to change)   Tab meter");
        return;
    }
    float cc = constrain(shownCents, -50.0f, 50.0f);
    uint16_t col = fabsf(cc) < 5 ? GREEN : fabsf(cc) < 15 ? AMBER : RED;
    c.fillTriangle(cx + cc * 2, y + 9, cx + cc * 2 - 5, y + 18, cx + cc * 2 + 5, y + 18, col);
    c.fillRect(cx + cc * 2 - 1, y - 9, 3, 18, col);
    // note name
    c.setFont(&fonts::FreeSansBold24pt7b);
    c.setTextColor(col);
    c.setTextDatum(top_center);
    String name = NAMES[((note % 12) + 12) % 12];
    c.drawString(name, cx, 20);
    int nameW = c.textWidth(name);
    c.setTextDatum(top_left);
    c.setFont(UI_F_BOLD);
    c.setTextColor(col);
    c.drawString(String(note / 12 - 1), cx + nameW / 2 + 2, 44);  // octave
    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    c.drawString(String(freq, 1) + " Hz", 6, 24);
    String ct = (cc >= 0 ? "+" : "") + String((int)roundf(cc)) + " cents";
    c.setTextDatum(top_right);
    c.drawString(ct, W - 6, 24);
    // nearest guitar string
    int gs = -1, bestD = 99;
    for (int i = 0; i < 6; i++)
        if (abs(GUITAR[i] - note) < bestD) {
            bestD = abs(GUITAR[i] - note);
            gs = i;
        }
    if (bestD <= 2) {
        c.setTextColor(bestD == 0 ? TEXT : FAINT);
        c.drawString("string " + String(GUITAR_NAMES[gs]), W - 6, 36);
    }
    c.setTextDatum(top_left);
    footer(c, fabsf(cc) < 5 ? "In tune!" : (cc < 0 ? "Flat: tune up" : "Sharp: tune down"));
}

static void sndDraw(M5Canvas& c) {
    c.fillScreen(BG);
    if (!buf || !work || !nsdf) {
        header(c, "Sound", RED);
        drawCentered("Not enough memory", 60, UI_F_BOLD, RED);
        return;
    }
    header(c, tunerMode ? "Tuner" : "Sound meter", RED, tunerMode ? "A4=" + String((int)a4) + "  Tab meter" : "Tab tuner");
    if (tunerMode) drawTuner(c);
    else drawMeter(c);
}

static bool sndAwake() { return true; }

const Tool SOUND = {"Sound", rgb(240, 70, 60), sndEnter, sndLeave, sndKey, sndTick, sndDraw, sndAwake};

}  // namespace tools
