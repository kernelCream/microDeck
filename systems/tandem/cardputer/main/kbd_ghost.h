// The Cardputer ADV's keys have no diodes (M5Stack's schematic, sheet 2): with three keys down that are corners of a
// rectangle in the matrix, the fourth corner reads as pressed too. Left + right + up "presses" Enter; left + right + down,
// Space. This sorts out the key that nobody pressed. Pure logic: tested on the PC (shared/kbd/test.cpp).
//
// Of a rectangle's four corners the two that came last are the third real key and the phantom, in either order. The keys the
// games are played with (STRONG: the arrows on the right, Q W E A S D on the left) can't be each other's phantoms, so the
// other one goes. A key outside them waits 30 ms (a scan of the matrix and a bit) when two or more are down already.
#pragma once
#include <stdint.h>

namespace kbd {
struct Ghost {
    static constexpr uint64_t STRONG = 1ull << 39 | 1ull << 52 | 1ull << 53 | 1ull << 54 |     // ; , . /
                                       1ull << 15 | 1ull << 16 | 1ull << 17 | 1ull << 30 | 1ull << 31 | 1ull << 32;   // Q W E A S D
    static constexpr uint32_t WAIT = 30;
    static int row(int k) { return k % 14 / 2; }
    static int col(int k) { return k / 14 + 4 * (k % 14 & 1); }
    static int key(int r, int c) { return c % 4 * 14 + r * 2 + (c > 3); }

    uint64_t raw = 0, shown = 0, dropped = 0, waiting = 0;
    uint32_t at[56] = {};

    // out(key, down): what is really pressed and let go
    template <class F> void change(int k, bool down, uint32_t now, F out)
    {
        const uint64_t b = 1ull << k;
        if (!down) {
            if (waiting & b) shown |= b, out(k, true);   // a very short press
            raw &= ~b, dropped &= ~b, waiting &= ~b;
            if (shown & b) shown &= ~b, out(k, false);
            return;
        }
        if (raw & b) return;
        const bool crowd = (raw & (raw - 1)) != 0;
        raw |= b, at[k] = now;
        for (int c = 0; c < 8; c++)
            for (int r = 0; r < 7; r++) {
                if (c == col(k) || r == row(k)) continue;
                const int q[4] = {k, key(row(k), c), key(r, col(k)), key(r, c)};
                bool all = true;
                for (int x : q) all &= (raw >> x & 1) && !(dropped >> x & 1);
                if (all) drop(weakest(q), out);
            }
        if (dropped & b) return;
        if (crowd && !(STRONG & b)) waiting |= b; else shown |= b, out(k, true);
    }
    template <class F> void tick(uint32_t now, F out)
    {
        if (!waiting) return;
        for (int k = 0; k < 56; k++)
            if ((waiting >> k & 1) && now - at[k] >= WAIT) {
                waiting &= ~(1ull << k);
                if (joined(k)) dropped |= 1ull << k; else shown |= 1ull << k, out(k, true);
            }
    }
    void clear() { raw = shown = dropped = waiting = 0; }

private:
    bool joined(int k) const   // do the keys that are down explain this one, however far round?
    {
        int rows = 1 << row(k), cols = 0;
        for (int again = 1; again;) {
            again = 0;
            for (int i = 0; i < 56; i++) {
                if (!(shown >> i & 1)) continue;
                const int r = 1 << row(i), c = 1 << col(i);
                if (!(rows & r) != !(cols & c)) rows |= r, cols |= c, again = 1;
            }
        }
        return cols >> col(k) & 1;
    }
    int weakest(const int *q) const
    {
        int s[4] = {q[0], q[1], q[2], q[3]};   // newest first
        for (int i = 0; i < 4; i++) for (int j = i + 1; j < 4; j++) if ((int32_t)(at[s[j]] - at[s[i]]) > 0) { int t = s[i]; s[i] = s[j]; s[j] = t; }
        int n = 2;
        while (n < 4 && at[s[1]] - at[s[n]] < WAIT) n++;
        for (int i = 0; i < n; i++) if (!(STRONG >> s[i] & 1)) return s[i];
        return s[0];
    }
    template <class F> void drop(int k, F out)
    {
        const uint64_t b = 1ull << k;
        dropped |= b, waiting &= ~b;
        if (shown & b) shown &= ~b, out(k, false);
    }
};
}  // namespace kbd
