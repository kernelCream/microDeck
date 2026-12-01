// Fuzzy matching the way VS Code's quick open and suggestions feel (after its filters.ts, MIT): the
// letters of the query in order, scored up for runs of consecutive letters, for word starts (after
// _ . / - space, or a capital in camelCase) and for the very first letter; case-insensitive, with a
// small bonus for matching case. Returns -1 for no match; *bits marks the matched characters.
#pragma once
#include <ctype.h>
#include <stdint.h>
#include <string.h>

static inline bool fz_word_start(const char *s, int i)
{
    if (i == 0) return true;
    char p = s[i - 1], c = s[i];
    if (p == '_' || p == '.' || p == '/' || p == '-' || p == ' ' || p == ':') return true;
    return islower((unsigned char)p) && isupper((unsigned char)c);
}

// best score over the ways the query can be placed (a small dynamic programme, words up to 64 chars)
static inline int fuzzy_score(const char *q, const char *s, uint32_t *bits)
{
    int n = (int)strlen(q), m = (int)strlen(s);
    if (bits) *bits = 0;
    if (!n) return 0;
    if (n > m || m > 64 || n > 32) {
        // too long to score: a plain substring test
        const char *h = s;
        for (; *h; h++) {
            int k = 0;
            while (k < n && h[k] && tolower((unsigned char)h[k]) == tolower((unsigned char)q[k])) k++;
            if (k == n) return 1;
        }
        return -1;
    }
    // S[i][j]: best score with q[0..i] matched and q[i] at s[j]
    static int16_t S[32][64];
    static int8_t B[32][64];   // where q[i-1] was for that best
    for (int i = 0; i < n; i++) {
        for (int j = 0; j < m; j++) {
            S[i][j] = -1;
            if (tolower((unsigned char)q[i]) != tolower((unsigned char)s[j])) continue;
            int bonus = 1;
            if (q[i] == s[j]) bonus += 1;
            if (fz_word_start(s, j)) bonus += 8;
            if (j == 0) bonus += 6;
            if (i == 0) { S[i][j] = (int16_t)(bonus - (j > 0 && !fz_word_start(s, j) ? 3 : 0)); B[i][j] = -1; continue; }
            int best = -1, from = -1;
            for (int k = i - 1; k < j; k++) {
                if (S[i - 1][k] < 0) continue;
                int v = S[i - 1][k] + bonus + (k == j - 1 ? 7 : -(j - k - 1 > 3 ? 3 : j - k - 1));
                if (v > best) { best = v; from = k; }
            }
            if (best >= 0) { S[i][j] = (int16_t)best; B[i][j] = (int8_t)from; }
        }
    }
    int best = -1, at = -1;
    for (int j = 0; j < m; j++)
        if (S[n - 1][j] > best) { best = S[n - 1][j]; at = j; }
    if (best < 0) return -1;
    if (bits) {
        uint32_t b = 0;
        for (int i = n - 1; i >= 0 && at >= 0; i--) {
            if (at < 32) b |= 1u << at;
            at = B[i][at];
        }
        *bits = b;
    }
    // shorter targets win ties
    return best * 4 - (m - n);
}
