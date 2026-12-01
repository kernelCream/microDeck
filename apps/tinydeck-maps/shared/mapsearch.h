// TinyDeck Maps: search, straight from the pack's files (portable: the PC tests it too).
//
// words.idx holds every word of every name, sorted. The longest word typed is looked up (as the start
// of a word), the entries found are ranked by importance, closeness and whether the word was typed in
// full, and the best are read from names.dat and checked against the other words typed.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "mapfmt.h"

namespace msearch {

struct Result {
    char name[80];     // Latin-1
    char detail[80];
    uint8_t kind, zoom, importance;
    uint32_t x, y;
    float metres;      // from where the search was made
};

// Latin-1 letter -> its plain lower-case letter (0: not part of a word)
inline char fold(uint8_t c)
{
    if (c >= 'A' && c <= 'Z') return (char)(c + 32);
    if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) return (char)c;
    if (c < 0xC0) return 0;
    static const char *const HI = "aaaaaaaceeeeiiiidnooooo\0ouuuuyts" "aaaaaaaceeeeiiiidnooooo\0ouuuuyty";
    return HI[c - 0xC0];
}

// the words of s (lower case, plain letters); apostrophes join ("O'Neil" -> "oneil")
inline int split(const char *s, int n, char words[][24], int maxw)
{
    int k = 0, len = 0;
    for (int i = 0; i <= n; i++) {
        uint8_t c = i < n ? (uint8_t)s[i] : 0;
        if (c == '\'') continue;
        char f = c ? fold(c) : 0;
        if (f) {
            if (len < 23 && k < maxw) words[k][len++] = f;
        } else if (len) {
            words[k][len] = 0;
            if (++k >= maxw) return k;
            len = 0;
        }
    }
    return k;
}

inline bool stop_word(const char *w)
{
    static const char *const S[] = {"the", "of", "and", "at", "a", "de", "la", "el", "du", "des", "le", "los", "las", "del"};
    for (const char *s : S)
        if (!strcmp(w, s)) return true;
    return false;
}

class Search {
public:
    // dir: the pack's folder; cx, cy: where to measure from (world units)
    int run(const char *dir, const char *query, double cx, double cy, Result *out, int maxr)
    {
        char qw[6][24];
        int nq = split(query, (int)strlen(query), qw, 6);
        // the stop words only count when they are all there is
        int keep = 0;
        for (int i = 0; i < nq; i++)
            if (!stop_word(qw[i])) keep++;
        if (keep) {
            int k = 0;
            for (int i = 0; i < nq; i++)
                if (!stop_word(qw[i])) memmove(qw[k++], qw[i], 24);
            nq = k;
        }
        if (!nq) return 0;
        int key = 0;
        for (int i = 1; i < nq; i++)
            if (strlen(qw[i]) > strlen(qw[key])) key = i;
        char path[160];
        snprintf(path, sizeof path, "%s/words.idx", dir);
        FILE *wf = fopen(path, "rb");
        if (!wf) return 0;
        snprintf(path, sizeof path, "%s/names.dat", dir);
        FILE *nf = fopen(path, "rb");
        if (!nf) { fclose(wf); return 0; }
        fseek(wf, 0, SEEK_END);
        long n = ftell(wf) / (long)sizeof(mapfmt::Word);
        char pre[11];
        int pl = (int)strlen(qw[key]);
        if (pl > 10) pl = 10;
        memcpy(pre, qw[key], pl);
        pre[pl] = 0;
        bool whole_key = strlen(qw[key]) <= 10;
        // the first entry starting with pre
        long lo = 0, hi = n;
        mapfmt::Word w;
        while (lo < hi) {
            long mid = (lo + hi) / 2;
            fseek(wf, mid * (long)sizeof w, SEEK_SET);
            if (fread(&w, sizeof w, 1, wf) != 1) break;
            if (strncmp(w.key, pre, pl) < 0) lo = mid + 1;
            else hi = mid;
        }
        // rank what starts with it
        struct Cand { uint32_t rec; float score; };
        static Cand cand[MAXC];
        int nc = 0;
        fseek(wf, lo * (long)sizeof w, SEEK_SET);
        static mapfmt::Word buf[64];
        long scanned = 0;
        bool done = false;
        while (!done && scanned < 3000) {
            int got = (int)fread(buf, sizeof w, 64, wf);
            if (got <= 0) break;
            for (int i = 0; i < got; i++, scanned++) {
                const mapfmt::Word &e = buf[i];
                if (strncmp(e.key, pre, pl)) { done = true; break; }
                float score = e.importance;
                int klen = (int)strnlen(e.key, 10);
                if (klen == pl && whole_key) score += 22;   // the whole word, not just its start
                else score -= (klen - pl) * 0.8f;
                double dx = (e.cx * 65536.0 + 32768 - cx), dy = (e.cy * 65536.0 + 32768 - cy);
                float units = (float)sqrt(dx * dx + dy * dy);
                score -= 9 * log2f(1 + units / 400000.0f);       // ~ 0.1 km steps at mid-latitudes
                add(cand, nc, e.rec, score);
            }
        }
        // the best, read and checked against the other words
        for (int i = 1; i < nc; i++)
            for (int k = i; k > 0 && cand[k].score > cand[k - 1].score; k--) { Cand t = cand[k]; cand[k] = cand[k - 1]; cand[k - 1] = t; }
        int nr = 0;
        for (int i = 0; i < nc && nr < maxr; i++) {
            Result r;
            if (!record(nf, cand[i].rec, r)) continue;
            if (nq > 1 && !matches(r, qw, nq, key)) continue;
            double dx = r.x - cx, dy = r.y - cy;
            double lat = atan(sinh(3.14159265358979 * (1 - 2 * cy / 4294967296.0)));
            r.metres = (float)(sqrt(dx * dx + dy * dy) * 40075016.686 * cos(lat) / 4294967296.0);
            // the same name close by (a street in pieces): once is enough
            bool dup = false;
            for (int k = 0; k < nr && !dup; k++)
                dup = !strcmp(out[k].name, r.name) && !strcmp(out[k].detail, r.detail);
            if (dup) continue;
            out[nr++] = r;
        }
        fclose(wf);
        fclose(nf);
        return nr;
    }

private:
    static const int MAXC = 48;
    template <class C>
    static void add(C *cand, int &nc, uint32_t rec, float score)
    {
        for (int i = 0; i < nc; i++)
            if (cand[i].rec == rec) { if (score > cand[i].score) cand[i].score = score; return; }
        if (nc < MAXC) { cand[nc++] = {rec, score}; return; }
        int worst = 0;
        for (int i = 1; i < nc; i++)
            if (cand[i].score < cand[worst].score) worst = i;
        if (score > cand[worst].score) cand[worst] = {rec, score};
    }
    static bool record(FILE *f, uint32_t off, Result &r)
    {
        uint8_t h[13];
        if (fseek(f, off, SEEK_SET) || fread(h, 1, 13, f) != 13) return false;
        r.kind = h[0], r.importance = h[1], r.zoom = h[2];
        int nl = h[3];
        r.x = (uint32_t)h[4] | (uint32_t)h[5] << 8 | (uint32_t)h[6] << 16 | (uint32_t)h[7] << 24;
        r.y = (uint32_t)h[8] | (uint32_t)h[9] << 8 | (uint32_t)h[10] << 16 | (uint32_t)h[11] << 24;
        int dl = h[12];
        char tmp[512];
        if (fread(tmp, 1, nl + dl, f) != (size_t)(nl + dl)) return false;
        int a = nl < 79 ? nl : 79, b = dl < 79 ? dl : 79;
        memcpy(r.name, tmp, a), r.name[a] = 0;
        memcpy(r.detail, tmp + nl, b), r.detail[b] = 0;
        return true;
    }
    // every word typed starts some word of the name (or of the detail: "park midtown")
    static bool matches(const Result &r, char qw[][24], int nq, int skip)
    {
        char nw[16][24];
        int n = split(r.name, (int)strlen(r.name), nw, 12);
        n += split(r.detail, (int)strlen(r.detail), nw + n, 16 - n);
        for (int i = 0; i < nq; i++) {
            if (i == skip) continue;
            bool ok = false;
            for (int k = 0; k < n && !ok; k++) ok = !strncmp(nw[k], qw[i], strlen(qw[i]));
            if (!ok) return false;
        }
        return true;
    }
};

}  // namespace msearch
