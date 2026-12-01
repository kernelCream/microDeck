// CLUMP's theme ("Roll, Roll, Breakfast!"): an original, slightly odd Japanese-pop tune. Pentatonic
// melodies (yo and in scales) over jazzy chords; a little singing voice that goes "na-na" (two formant
// filters on a buzzy wave, sliding between notes), a koto (a plucked string: Karplus-Strong), slap
// bass, an electric piano, claps, cowbell, a taiko and a woodblock. 16th notes with a swing.
#include "music.h"
#include <math.h>
#include <string.h>
#include <stdint.h>

namespace music {
static const int SR = 16000;
static float SINT[1024];
static inline float sn(float ph) { ph -= (int)ph; if (ph < 0) ph += 1; return SINT[(int)(ph * 1024) & 1023]; }
static uint32_t s_seed = 99;
static inline float noise() { s_seed ^= s_seed << 13; s_seed ^= s_seed >> 17; s_seed ^= s_seed << 5; return (int32_t)s_seed / 2147483648.0f; }
static inline float mtof(int m) { return 440.0f * powf(2.0f, (m - 69) / 12.0f); }

// ================================================================ the song
// a section: bars of 16 steps. lead: a token a step (C5, F#5, Bb4; '.' holds, '-' rests).
// chords: one a half-bar (Fmaj7 Em7 Dm7 G7 C Am Dm ...). bass: steps relative to the chord's root
// ("0", "12", "7", "10"; '.' hold, '-' rest), a bar long, repeated. drums: a bar of k s c h b t w.
struct Section {
    int bars;
    uint8_t voice;          // 0 sings "oo", 1 sings "na", 2 the koto takes the tune
    bool arp;               // the koto picks out the chords underneath
    int shift;              // transpose (semitones)
    const char *lead, *chords, *bass, *drums;
};
static const Section SONG[] = {
    // A: the verse
    {8, 0, true, 0,
     "A5 . C6 . E6 . - C6 D6 . C6 . A5 . - . "
     "G5 . B5 . D6 . - B5 C6 . B5 . G5 . - . "
     "F5 . A5 . C6 . D6 . E6 . D6 . C6 . A5 . "
     "B5 . . . G5 . . . D6 . . . - . - . "
     "A5 . C6 . E6 . G6 . F6 . E6 . C6 . - . "
     "G5 . B5 . E6 . F6 . E6 . D6 . B5 . - . "
     "C6 . . A5 C6 . D6 . E6 . . . G6 . E6 . "
     "F#6 . E6 . D6 . C6 . B5 . A5 . G5 . - . ",
     "Fmaj7 Fmaj7 Em7 Em7 Dm7 Dm7 G7 G7 Fmaj7 Fmaj7 Em7 Em7 Am7 Am7 D7 G7",
     "0 - 12 - - 0 7 - 0 - 12 - 10 - 7 -",
     "k-h-s-hkk-h-s-hb"},
    // B: the chorus, sung "na-na-na"
    {8, 1, false, 0,
     "E5 E5 G5 . A5 . G5 . E5 . D5 . C5 . - . "
     "E5 E5 G5 . A5 . C6 . A5 . G5 . E5 . - . "
     "F5 F5 A5 . C6 . A5 . G5 . F5 . D5 . - . "
     "G5 . . . A5 . B5 . D6 . . . - . - . "
     "E5 E5 G5 . A5 . G5 . E5 . D5 . C5 . - . "
     "E5 E5 G5 . A5 . C6 . D6 . C6 . A5 . - . "
     "F5 . A5 . C6 . D6 . E6 . D6 . B5 . G5 . "
     "C6 . . . . . . . - . G5 . E5 . C5 . ",
     "C C Am Am F F G G C C Am Am F G C C",
     "0 - 0 12 - 0 - 7 0 - 0 12 - 7 5 -",
     "k-hck-hck-hck-hc"},
    // C: the odd bit (the "in" scale, koto and taiko)
    {4, 2, false, 0,
     "D5 Eb5 G5 A5 Bb5 A5 G5 Eb5 D5 - D5 - Bb4 . A4 . "
     "D5 Eb5 G5 A5 Bb5 . A5 . G5 . Eb5 . D5 . - . "
     "D6 Eb6 G6 A6 Bb6 A6 G6 Eb6 D6 - D6 - Bb5 . A5 . "
     "G5 . A5 . Bb5 . A5 . G5 . Eb5 . D5 . . . ",
     "Dm Dm Dm Dm Ebmaj7 Ebmaj7 Dm Dm",
     "0 - - 0 - - 1 - 0 - - 0 - - -2 -",
     "t--w-tw-t-w-tww-"},
    // B again, a step higher: the big finish
    {8, 1, true, 2,
     "E5 E5 G5 . A5 . G5 . E5 . D5 . C5 . - . "
     "E5 E5 G5 . A5 . C6 . A5 . G5 . E5 . - . "
     "F5 F5 A5 . C6 . A5 . G5 . F5 . D5 . - . "
     "G5 . . . A5 . B5 . D6 . . . - . - . "
     "E5 E5 G5 . A5 . G5 . E5 . D5 . C5 . - . "
     "E5 E5 G5 . A5 . C6 . D6 . C6 . A5 . - . "
     "F5 . A5 . C6 . D6 . E6 . D6 . B5 . G5 . "
     "C6 . . . . . . . - . G5 . E5 . C5 . ",
     "C C Am Am F F G G C C Am Am F G C C",
     "0 - 0 12 - 0 - 7 0 - 0 12 - 7 5 -",
     "kbhck-hckbhck-hc"},
};
static const int NSEC = sizeof SONG / sizeof SONG[0];

// parsed
struct Bar { int8_t lead[16]; int8_t chord[2][4]; int8_t root[2]; };
static Bar s_bars[40];
static uint8_t s_sec_of[40];
static int s_nbars;
static const int8_t REST = -100, HOLD = -101;
static int8_t s_bass[NSEC][16];
static char s_drum[NSEC][17];

static int parse_note(const char *&p, bool *minor_out = nullptr, int *qual = nullptr)
{
    while (*p == ' ') p++;
    if (!*p) return -100;
    if (*p == '.') { p++; return -1; }
    if (*p == '-') { p++; return 0; }
    static const int base[7] = {9, 11, 0, 2, 4, 5, 7};
    int n = base[*p - 'A'];
    p++;
    if (*p == '#') { n++; p++; }
    else if (*p == 'b') { n--; p++; }
    if (qual) {
        // a chord: quality follows (maj7, m7, 7, m, or nothing)
        int q = 0;
        if (!strncmp(p, "maj7", 4)) { q = 1; p += 4; }
        else if (!strncmp(p, "m7", 2)) { q = 2; p += 2; }
        else if (*p == '7') { q = 3; p++; }
        else if (*p == 'm') { q = 4; p++; }
        *qual = q;
        while (*p && *p != ' ') p++;
        return 48 + n;
    }
    int oct = *p++ - '0';
    (void)minor_out;
    return 12 * (oct + 1) + n;
}
static void parse()
{
    s_nbars = 0;
    for (int s = 0; s < NSEC; s++) {
        const Section &S = SONG[s];
        const char *lp = S.lead, *cp = S.chords;
        for (int b = 0; b < S.bars && s_nbars < 40; b++) {
            Bar &B = s_bars[s_nbars];
            for (int k = 0; k < 16; k++) { int n = parse_note(lp); B.lead[k] = (int8_t)(n == -100 ? 0 : (n > 0 ? n + S.shift : n)); }
            for (int h = 0; h < 2; h++) {
                int q = 0;
                int r = parse_note(cp, nullptr, &q);
                if (r == -100) r = 48;
                r += S.shift;
                static const int8_t IV[5][4] = {{0, 4, 7, 12}, {0, 4, 7, 11}, {0, 3, 7, 10}, {0, 4, 7, 10}, {0, 3, 7, 12}};
                for (int k = 0; k < 4; k++) B.chord[h][k] = (int8_t)(r + 12 + IV[q][k]);
                B.root[h] = (int8_t)(r - 12);
            }
            s_sec_of[s_nbars++] = (uint8_t)s;
        }
        // bass and drums, a bar each
        const char *bp = S.bass;
        for (int k = 0; k < 16; k++) {
            while (*bp == ' ') bp++;
            if (*bp == '.') { s_bass[s][k] = HOLD; bp++; }
            else if (*bp == '-' && (bp[1] == ' ' || !bp[1])) { s_bass[s][k] = REST; bp++; }
            else if (*bp) { int v = 0, sg = 1; if (*bp == '-') { sg = -1; bp++; } while (*bp >= '0' && *bp <= '9') v = v * 10 + (*bp++ - '0'); s_bass[s][k] = (int8_t)(sg * v); }
            else s_bass[s][k] = REST;
        }
        memcpy(s_drum[s], S.drums, 16);
        s_drum[s][16] = 0;
    }
}

// ================================================================ the band
struct Svf { float low, band; };
static inline float svf_bp(Svf &f, float in, float fc, float q)
{
    float k = 2 * sn(fc * (0.5f / SR));
    f.low += k * f.band;
    float high = in - f.low - q * f.band;
    f.band += k * high;
    return f.band;
}
// the singer
static struct { float ph, f, ft, env, age, vib; bool on; uint8_t vowel; Svf a, b; float f1, f2; } V;
// the koto: three plucked strings
struct Ks { float buf[256]; int n, i; float last, amp; };
static Ks K[3];
static int s_kn;
// slap bass, electric piano, drums
static struct { float ph, f, ft, env; } B;
static struct { float ph[4], f[4], env; } EP;
static struct { float kick, kf, kph, snare, clap, clap_t, hat, bell, bell_ph1, bell_ph2, taiko, tf, tph, wood, wph; } D;
static float s_hp;

static void pluck(float f, float amp)
{
    Ks &k = K[s_kn];
    s_kn = (s_kn + 1) % 3;
    int n = (int)(SR / f);
    if (n < 4) n = 4;
    if (n > 255) n = 255;
    k.n = n; k.i = 0; k.amp = amp; k.last = 0;
    for (int i = 0; i < n; i++) k.buf[i] = noise() * 0.8f + (i < n / 2 ? 0.2f : -0.2f);
}

static int s_step = -1, s_song = -1;
static float s_step_t = 0;
static const float BPM = 150, SWING = 0.58f;

void start(int song)
{
    static bool init;
    if (!init) {
        for (int i = 0; i < 1024; i++) SINT[i] = sinf(i * 6.2831853f / 1024);
        parse();
        init = true;
    }
    s_song = song;
    s_step = -1;
    s_step_t = 0;
    V.on = false; V.env = 0;
    memset(&D, 0, sizeof D);
    B.env = EP.env = 0;
}

static void step_event(int st)
{
    int bar = (st / 16) % s_nbars, k = st % 16;
    const Bar &b = s_bars[bar];
    int sec = s_sec_of[bar];
    const Section &S = SONG[sec];
    int half = k / 8;
    // the tune
    int ln = b.lead[k];
    if (ln > 0) {
        if (S.voice == 2) pluck(mtof(ln), 0.55f);
        else {
            V.ft = mtof(ln);
            if (!V.on || V.env < 0.05f) V.f = V.ft;
            V.on = true; V.age = 0; V.vowel = S.voice;
        }
    } else if (ln == 0) V.on = false;
    // the koto under the verse: the chord, up and down
    if (S.arp && (k & 1) == 0) {
        static const uint8_t ORD[8] = {0, 1, 2, 3, 2, 1, 2, 3};
        pluck(mtof(b.chord[half][ORD[(k / 2) & 7]] + 12), 0.22f);
    }
    // the bass
    int bv = s_bass[sec][k];
    if (bv != REST && bv != HOLD) { B.ft = mtof(b.root[half] + bv); B.f = B.ft * 1.6f; B.env = 1; }
    else if (bv == REST && k % 4 == 3) B.env *= 0.5f;
    // the electric piano: a stab on the off-beats
    if (k == 2 || k == 6 || k == 10 || k == 14 || (S.voice == 1 && (k == 3 || k == 11))) {
        for (int i = 0; i < 4; i++) EP.f[i] = mtof(b.chord[half][i]);
        EP.env = 1;
    }
    // the drums
    switch (s_drum[sec][k]) {
        case 'k': D.kick = 1; D.kf = 160; break;
        case 's': D.snare = 1; break;
        case 'c': D.clap = 1; D.clap_t = 0; break;
        case 'b': D.bell = 1; break;
        case 't': D.taiko = 1; D.tf = 120; break;
        case 'w': D.wood = 1; break;
    }
    if (s_drum[sec][k] == 'h' || (k & 1) == 0) D.hat = (k & 3) == 2 ? 0.7f : 0.35f;
    if (s_drum[sec][k] == 'k' && (k == 0 || k == 8)) D.hat = 0.2f;
}

float sample()
{
    if (s_song < 0) return 0;
    const float dt = 1.0f / SR;
    // the clock: 16ths, the off ones a little late
    s_step_t -= dt;
    if (s_step_t <= 0) {
        s_step++;
        float six = 15.0f / BPM;
        s_step_t += (s_step & 1) ? six * 2 * (1 - SWING) : six * 2 * SWING;
        step_event(s_step);
    }
    float out = 0;
    // ---- the singer: a buzzy wave through two formants, sliding to each note
    V.f += (V.ft - V.f) * 0.004f;
    V.age += dt;
    float vib = 1 + 0.012f * sn(V.age * 5.5f) * fminf(1, V.age * 2.5f);
    V.ph += V.f * vib * dt;
    if (V.ph >= 1) V.ph -= 1;
    float saw = V.ph * 2 - 1;
    float target = V.on ? 1.0f : 0;
    V.env += (target - V.env) * (V.on ? 0.01f : 0.004f);
    float f1, f2;
    if (V.vowel == 1) {   // "na": a nasal start, opening to "a"
        float o = fminf(1, V.age / 0.05f);
        f1 = 260 + (760 - 260) * o; f2 = 1750 + (1250 - 1750) * o;
    } else { f1 = 330; f2 = 850; }   // "oo"
    V.f1 += (f1 - V.f1) * 0.05f; V.f2 += (f2 - V.f2) * 0.05f;
    float voice = svf_bp(V.a, saw, V.f1, 0.18f) + 0.55f * svf_bp(V.b, saw, V.f2, 0.15f);
    out += voice * V.env * 0.32f;
    // ---- the koto
    for (auto &k : K) {
        if (k.amp < 0.001f) continue;
        float x = k.buf[k.i];
        int j = (k.i + 1) % k.n;
        float y = (x + k.buf[j]) * 0.497f;
        k.buf[k.i] = y;
        k.i = j;
        out += x * k.amp * 0.45f;
        k.amp *= 0.99993f;
    }
    // ---- slap bass: a quick bend down onto the note
    B.f += (B.ft - B.f) * 0.02f;
    B.ph += B.f * dt;
    if (B.ph >= 1) B.ph -= 1;
    float tri = B.ph < 0.5f ? B.ph * 4 - 1 : 3 - B.ph * 4;
    out += (tri * 0.8f + (B.ph < 0.5f ? 0.25f : -0.25f)) * B.env * 0.34f;
    B.env *= 1 - 7 * dt;
    // ---- electric piano
    if (EP.env > 0.002f) {
        float e = 0;
        for (int i = 0; i < 4; i++) {
            EP.ph[i] += EP.f[i] * dt;
            if (EP.ph[i] >= 1) EP.ph[i] -= 1;
            e += sn(EP.ph[i]) + 0.25f * sn(EP.ph[i] * 2);
        }
        out += e * EP.env * 0.045f;
        EP.env *= 1 - 9 * dt;
    }
    // ---- drums
    float nz = noise();
    D.kph += D.kf * dt; if (D.kph >= 1) D.kph -= 1;
    out += sn(D.kph) * D.kick * 0.5f;
    D.kf *= 1 - 10 * dt; if (D.kf < 48) D.kf = 48;
    D.kick *= 1 - 14 * dt;
    out += (nz * 0.7f + sn(D.kph * 1.2f) * 0.3f) * D.snare * 0.2f;
    D.snare *= 1 - 20 * dt;
    if (D.clap > 0.001f) {
        D.clap_t += dt;
        float burst = (D.clap_t < 0.008f || (D.clap_t > 0.012f && D.clap_t < 0.02f) || D.clap_t > 0.024f) ? 1 : 0.2f;
        out += nz * D.clap * burst * 0.25f;
        D.clap *= 1 - 18 * dt;
    }
    s_hp += (nz - s_hp) * 0.55f;
    out += (nz - s_hp) * D.hat * 0.07f;
    D.hat *= 1 - 70 * dt;
    if (D.bell > 0.001f) {
        D.bell_ph1 += 587 * dt; D.bell_ph2 += 845 * dt;
        D.bell_ph1 -= (int)D.bell_ph1; D.bell_ph2 -= (int)D.bell_ph2;
        out += ((D.bell_ph1 < 0.5f ? 1 : -1) + (D.bell_ph2 < 0.5f ? 1 : -1)) * D.bell * 0.06f;
        D.bell *= 1 - 16 * dt;
    }
    if (D.taiko > 0.001f) {
        D.tph += D.tf * dt; if (D.tph >= 1) D.tph -= 1;
        out += (sn(D.tph) * 0.9f + nz * 0.15f) * D.taiko * 0.55f;
        D.tf *= 1 - 3 * dt; if (D.tf < 60) D.tf = 60;
        D.taiko *= 1 - 5 * dt;
    }
    if (D.wood > 0.001f) {
        D.wph += 1150 * dt; if (D.wph >= 1) D.wph -= 1;
        out += (sn(D.wph) + 0.4f * sn(D.wph * 2.7f)) * D.wood * 0.18f;
        D.wood *= 1 - 45 * dt;
    }
    return out;
}
}  // namespace music
