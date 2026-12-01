// The dice. Rules a producer would use, per style:
//  - drums from the genre's grammar (four on the floor, boom-bap, half-time trap with hat rolls...),
//    each with a few variations and a little randomness, never mush;
//  - chords from progressions that work in the scale, changing at the half bar;
//  - bass and lead built on whatever chords the chord track has (dice one track, it still fits):
//    chord tones on strong steps, passing notes between, the lead answering its own first half.
#include "gen.h"
#include "song.h"
#include "esp_random.h"
#include <string.h>

namespace gen {
namespace {

using song::S;

inline int rnd(int n) { return n > 0 ? (int)(esp_random() % (uint32_t)n) : 0; }
inline bool chance(int pct) { return rnd(100) < pct; }

void put(int p, int t, int s, uint8_t f = 0, uint8_t n = 0)
{
    S.pat[p][t][s & 15].f = (uint8_t)(ST_ON | f);
    S.pat[p][t][s & 15].n = n;
}

void euclid(int p, int t, int k, int rot, uint8_t f = 0)
{
    for (int i = 0; i < 16; i++)
        if (((i * k) % 16) < k) put(p, t, i + rot, f);
}

void put_list(int p, int t, const int8_t *steps, uint8_t f = 0)
{
    for (int i = 0; steps[i] >= 0; i++) put(p, t, steps[i], f);
}

const int8_t *pick(const int8_t *const *opts, int n) { return opts[rnd(n)]; }

void kick(int p)
{
    int st = S.g.style;
    if (st == STYLE_HOUSE || (st == STYLE_SYNTHWAVE && chance(50)) || (st == STYLE_CHIP && chance(40))) {
        for (int i = 0; i < 16; i += 4) put(p, TR_KICK, i, i == 0 ? ST_ACCENT : 0);
        if (chance(30)) put(p, TR_KICK, 14);
        if (st == STYLE_HOUSE && chance(20)) put(p, TR_KICK, 15);
        return;
    }
    static const int8_t lofi_a[] = {0, 10, -1}, lofi_b[] = {0, 7, 10, -1}, lofi_c[] = {0, 3, 10, -1}, lofi_d[] = {0, 9, 11, -1};
    static const int8_t trap_a[] = {0, 7, 10, -1}, trap_b[] = {0, 3, 10, 14, -1}, trap_c[] = {0, 6, 11, -1}, trap_d[] = {0, 10, 13, -1};
    static const int8_t wave_a[] = {0, 8, 10, -1}, wave_b[] = {0, 6, 8, -1};
    static const int8_t chip_a[] = {0, 8, 11, -1}, chip_b[] = {0, 6, 8, 14, -1};
    static const int8_t *const L[] = {lofi_a, lofi_b, lofi_c, lofi_d}, *const T[] = {trap_a, trap_b, trap_c, trap_d};
    static const int8_t *const W[] = {wave_a, wave_b}, *const C[] = {chip_a, chip_b};
    const int8_t *s = st == STYLE_LOFI ? pick(L, 4) : st == STYLE_TRAP ? pick(T, 4) : st == STYLE_SYNTHWAVE ? pick(W, 2) : pick(C, 2);
    put_list(p, TR_KICK, s);
    S.pat[p][TR_KICK][0].f |= ST_ACCENT;
}

void snare(int p)
{
    int st = S.g.style;
    if (st == STYLE_TRAP) put(p, TR_SNARE, 8, ST_ACCENT);
    else if (st == STYLE_HOUSE) { if (chance(40)) put(p, TR_SNARE, 12); return; }
    else { put(p, TR_SNARE, 4, ST_ACCENT); put(p, TR_SNARE, 12, ST_ACCENT); }
    if (st == STYLE_LOFI)   // ghost notes
        for (int i = 0; i < 2; i++) { int s = 1 + 2 * rnd(8); if (!(S.pat[p][TR_SNARE][s].f & ST_ON)) put(p, TR_SNARE, s); }
    if (st == STYLE_TRAP && chance(40)) put(p, TR_SNARE, 15);
    if (st == STYLE_SYNTHWAVE && chance(30)) put(p, TR_SNARE, 15);
}

void clap(int p)
{
    int st = S.g.style;
    if (st == STYLE_HOUSE) { put(p, TR_CLAP, 4, ST_ACCENT); put(p, TR_CLAP, 12, ST_ACCENT); if (chance(25)) put(p, TR_CLAP, 15); }
    else if (st == STYLE_TRAP) put(p, TR_CLAP, 8);
    else if (st == STYLE_SYNTHWAVE) { put(p, TR_CLAP, 4); put(p, TR_CLAP, 12); }
    else if (st == STYLE_LOFI && chance(40)) put(p, TR_CLAP, 12);
}

void hat(int p)
{
    int st = S.g.style;
    switch (st) {
        case STYLE_HOUSE:
            for (int i = 2; i < 16; i += 4) put(p, TR_HAT, i, ST_ACCENT);   // open hats on the off-beat
            for (int i = 0; i < 16; i++) if (!(S.pat[p][TR_HAT][i].f & ST_ON) && chance(35)) put(p, TR_HAT, i);
            break;
        case STYLE_TRAP: {
            bool sixteenths = chance(50);
            for (int i = 0; i < 16; i += sixteenths ? 1 : 2) put(p, TR_HAT, i);
            for (int r = 0; r < 2 + rnd(2); r++) {   // the rolls
                int s = 2 + 2 * rnd(7);
                S.pat[p][TR_HAT][s].f = (uint8_t)(ST_ON | ((1 + rnd(3)) << 2));
            }
            break;
        }
        case STYLE_SYNTHWAVE:
            for (int i = 0; i < 16; i++) put(p, TR_HAT, i, (i % 4 == 2) ? ST_ACCENT : 0);
            break;
        default:   // lo-fi and chip: swung eighths with a lift
            for (int i = 0; i < 16; i += 2) put(p, TR_HAT, i, 0);
            if (chance(50)) put(p, TR_HAT, 15);
            if (st == STYLE_LOFI && chance(40)) S.pat[p][TR_HAT][14].f |= ST_ACCENT;
            break;
    }
}

void perc(int p)
{
    static const uint8_t ks[] = {3, 5, 5, 7};
    int k = ks[rnd(4)];
    euclid(p, TR_PERC, k, 1 + rnd(3));
    for (int i = 0; i < 16; i++) if ((S.pat[p][TR_PERC][i].f & ST_ON) && chance(30)) S.pat[p][TR_PERC][i].f |= ST_CHANCE;
}

void chords(int p)
{
    bool minor = S.g.scale != SC_MAJOR && S.g.scale != SC_PENTA_MAJ;
    static const int8_t minor_prog[][2] = {{0, 5}, {0, 3}, {5, 6}, {0, 4}, {3, 4}, {0, 6}, {5, 3}, {0, 2}};
    static const int8_t major_prog[][2] = {{0, 4}, {0, 3}, {5, 3}, {3, 4}, {0, 5}, {5, 4}};
    const int8_t *pr = minor ? minor_prog[rnd(8)] : major_prog[rnd(6)];
    int a = pr[0], b = pr[1];
    int st = S.g.style;
    switch (st) {
        case STYLE_HOUSE: {
            static const int8_t sa[] = {3, 6, 11, 14, -1}, sb[] = {2, 6, 10, 14, -1}, sc[] = {0, 3, 8, 11, -1};
            static const int8_t *const opts[] = {sa, sb, sc};
            const int8_t *s = pick(opts, 3);
            for (int i = 0; s[i] >= 0; i++) put(p, TR_CHORD, s[i], 0, (uint8_t)(s[i] < 8 ? a : b));
            break;
        }
        case STYLE_CHIP:
            for (int i = 0; i < 16; i += 4) put(p, TR_CHORD, i, 0, (uint8_t)(i < 8 ? a : b));
            break;
        case STYLE_TRAP:
            put(p, TR_CHORD, 0, 0, (uint8_t)a);
            if (chance(70)) put(p, TR_CHORD, 8, 0, (uint8_t)b);
            break;
        default:   // lo-fi, synthwave: long chords, sometimes pushed a 16th early
            put(p, TR_CHORD, 0, 0, (uint8_t)a);
            put(p, TR_CHORD, chance(35) ? 7 : 8, 0, (uint8_t)b);
            break;
    }
}

void bass(int p)
{
    int st = S.g.style;
    auto root = [&](int s) { return (uint8_t)chord_at(p, s); };
    switch (st) {
        case STYLE_HOUSE:
            for (int i = 2; i < 16; i += 4) put(p, TR_BASS, i, chance(30) ? ST_ACCENT : 0, root(i));
            if (chance(50)) put(p, TR_BASS, 15, ST_SLIDE, (uint8_t)(root(15) + 7));
            if (chance(30)) put(p, TR_BASS, 7, 0, root(7));
            break;
        case STYLE_TRAP:   // 808: on the kicks, long, sliding up an octave now and then
            for (int i = 0; i < 16; i++)
                if (S.pat[p][TR_KICK][i].f & ST_ON) put(p, TR_BASS, i, 0, root(i));
            for (int i = 1; i < 16; i++)
                if ((S.pat[p][TR_BASS][i].f & ST_ON) && chance(35)) { S.pat[p][TR_BASS][i].f |= ST_SLIDE; S.pat[p][TR_BASS][i].n += 7; }
            break;
        case STYLE_SYNTHWAVE:
            for (int i = 0; i < 16; i += 2) put(p, TR_BASS, i, (i % 8) == 0 ? ST_ACCENT : 0, (uint8_t)(root(i) + ((i % 4) == 2 && chance(50) ? 7 : 0)));
            break;
        case STYLE_CHIP: {
            static const int8_t arp[] = {0, 4, 7, 4};
            for (int i = 0; i < 16; i++) put(p, TR_BASS, i, 0, (uint8_t)(root(i) + arp[i & 3]));
            break;
        }
        default: {   // lo-fi: root, a syncopation, an approach note into the change
            put(p, TR_BASS, 0, ST_ACCENT, root(0));
            put(p, TR_BASS, chance(50) ? 3 : 10, 0, root(3));
            put(p, TR_BASS, 8, 0, root(8));
            if (chance(60)) put(p, TR_BASS, 14, ST_SLIDE, (uint8_t)(root(15) + (chance(50) ? 1 : 4)));
            break;
        }
    }
}

void lead(int p)
{
    int st = S.g.style;
    static const uint8_t density[STYLE_COUNT] = {30, 40, 45, 45, 70};
    // first half: a motif on chord tones and passing notes; second half answers it
    int deg = 7 + rnd(3);
    uint8_t motif[8];
    bool on[8];
    for (int i = 0; i < 8; i++) {
        on[i] = (i == 0) || chance(density[st]);
        int chord = chord_at(p, i);
        int tones[3] = {chord + 7, chord + 9, chord + 11};
        if ((i % 4) == 0) deg = tones[rnd(3)];                  // strong step: a chord tone
        else deg += rnd(3) - 1;                                 // otherwise a step away
        if (deg < 4) deg = 4;
        if (deg > 14) deg = 14;
        motif[i] = (uint8_t)deg;
    }
    for (int i = 0; i < 8; i++) {
        if (!on[i]) continue;
        put(p, TR_LEAD, i, (i % 4 == 0) ? ST_ACCENT : 0, motif[i]);
        int j = i + 8;
        int shift = chord_at(p, j) - chord_at(p, i);
        bool vary = i >= 5 && chance(60);
        put(p, TR_LEAD, j, chance(15) ? ST_SLIDE : 0, (uint8_t)(motif[i] + shift + (vary ? rnd(3) - 1 : 0)));
    }
}

void make(int p, int t)
{
    memset(S.pat[p][t], 0, sizeof S.pat[p][t]);
    switch (t) {
        case TR_KICK: kick(p); break;
        case TR_SNARE: snare(p); break;
        case TR_CLAP: clap(p); break;
        case TR_HAT: hat(p); break;
        case TR_PERC: perc(p); break;
        case TR_CHORD: chords(p); break;
        case TR_BASS: bass(p); break;
        case TR_LEAD: lead(p); break;
    }
}

}  // namespace

int chord_at(int p, int s)
{
    for (int k = 0; k < 16; k++) {
        const gv_step_t &st = S.pat[p][TR_CHORD][(s - k + 16) & 15];
        if (st.f & ST_ON) return st.n;
    }
    return 0;
}

uint8_t note_for(int t, int p, int s)
{
    int c = chord_at(p, s);
    if (t == TR_CHORD) return (uint8_t)c;
    if (t == TR_LEAD) return (uint8_t)(c + 7);
    return (uint8_t)c;
}

void pattern(int p)
{
    // chords first: the bass and the lead are built on them
    make(p, TR_CHORD);
    for (int t = 0; t < GV_TRACKS; t++)
        if (t != TR_CHORD) make(p, t);
}

void track(int p, int t) { make(p, t); }

}  // namespace gen
