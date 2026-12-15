// Beat Quest on the Cardputer's screen: Beep the boombox coach, the home menu, the lesson map
// card, the coach's speech while you play, and the reward screen.
#include "qui.h"
#include "quest.h"
#include "song.h"
#include "engine.h"
#include "hw.h"
#include "board.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

namespace qui {
namespace {

using song::S;
uint32_t s_text_t0;
const char *s_text_last;
int s_home_sel;

inline uint16_t dim(uint16_t c, int pct)
{
    int r = (c >> 11) * pct / 100, g = ((c >> 5) & 63) * pct / 100, b = (c & 31) * pct / 100;
    return (uint16_t)(r << 11 | g << 5 | b);
}

int typed_chars(const char *t)
{
    if (t != s_text_last) { s_text_last = t; s_text_t0 = hw::millis(); }
    return (int)((hw::millis() - s_text_t0) / 22);
}

}  // namespace

// Beep: a little boombox. Its speakers are its eyes and they thump with the music.
void draw_beep(Gfx &g, int x, int y, int mood, bool talking)
{
    uint16_t body = 0x7C1F, face = 0x18E4;
    uint8_t lv[GV_TRACKS + 1];
    engine::levels(lv);
    int pulse = (lv[TR_KICK] > lv[GV_TRACKS] ? lv[TR_KICK] : lv[GV_TRACKS]) * 3 / 255;
    uint32_t now = hw::millis();
    bool blink = (now % 3200) < 120;
    if (!g.rows(y - 8, 70)) return;
    // handle
    g.round(x + 14, y - 6, 34, 10, 5, dim(body, 70));
    g.round(x + 18, y - 3, 26, 6, 3, col::BG);
    // body
    g.round(x, y, 62, 46, 9, body);
    g.round(x + 4, y + 4, 54, 38, 7, face);
    // speaker eyes
    for (int e = 0; e < 2; e++) {
        int cx = x + 17 + e * 28, cy = y + 18;
        if (mood == 2) {   // happy: ^ ^
            g.line(cx - 7, cy + 3, cx, cy - 4, col::TEXT);
            g.line(cx, cy - 4, cx + 7, cy + 3, col::TEXT);
            g.line(cx - 7, cy + 4, cx, cy - 3, col::TEXT);
            g.line(cx, cy - 3, cx + 7, cy + 4, col::TEXT);
        } else if (blink) {
            g.fill(cx - 7, cy, 15, 2, col::TEXT);
        } else {
            g.circle(cx, cy, 10, 0x0841);
            g.circle(cx, cy, 6 + pulse, 0x4A69);
            g.circle(cx, cy, 3 + pulse / 2, col::TEXT);
        }
    }
    // mouth
    int open = talking ? (int)((now / 90) % 3) : 0;
    if (mood == 2) open = 2;
    g.round(x + 25, y + 32, 12, 3 + open * 2, 2, mood == 1 ? 0xF206 : 0xEF5D);
    // little knobs
    g.circle(x + 8, y + 40, 2, dim(body, 60));
    g.circle(x + 54, y + 40, 2, dim(body, 60));
}

// A speech bubble with the text typing out. Returns true while it is still typing.
bool draw_bubble(Gfx &g, int x, int y, int w, int h, const char *text)
{
    g.round(x, y, w, h, 8, col::CARD2);
    g.tri(x, y + 20, x - 7, y + 26, x, y + 30, col::CARD2);
    int n = typed_chars(text);
    int len = (int)strlen(text);
    char line[64];
    int ly = y + 6, shown = 0;
    const char *p = text;
    while (*p && ly < y + h - 12) {
        const char *e = strchr(p, '\n');
        int l = e ? (int)(e - p) : (int)strlen(p);
        int k = l;
        if (shown + k > n) k = n - shown;
        if (k < 0) k = 0;
        snprintf(line, sizeof line, "%.*s", k, p);
        g.text(x + 7, ly, line, &F::Font2, col::TEXT);
        shown += l + 1;
        ly += 16;
        if (!e) break;
        p = e + 1;
    }
    return n < len;
}

void skip_typing() { s_text_t0 = 0; }

// ---------------------------------------------------------------- screens
void draw_home(Gfx &g)
{
    const gv_quest_t &Q = quest::state();
    g.fill(0, 0, LCD_W, LCD_H, col::BG);
    draw_beep(g, 10, 30, 0, false);
    g.text(82, 8, "microDeck", &F::Font2, col::DIM);
    g.text(82, 22, "GROOVE", &F::FreeSansBold9pt7b, 0x7C1F);
    static const char *const items[3] = {"Beat Quest", "Copy That Beat", "Studio"};
    char sub[3][24];
    int done = 0;
    for (int i = 0; i < GV_LESSONS; i++) done += quest::stars(i) > 0;
    snprintf(sub[0], 24, "%d/%d lessons", done, GV_LESSONS);
    snprintf(sub[1], 24, "level %d", quest::challenge_level() + 1);
    snprintf(sub[2], 24, "free play");
    for (int i = 0; i < 3; i++) {
        int y = 46 + i * 22;
        bool on = i == s_home_sel;
        g.round(80, y, 156, 20, 6, on ? col::CARD2 : col::CARD);
        if (on) g.fill(80, y + 4, 3, 12, 0x7C1F);
        g.text(88, y + 10, items[i], &F::Font2, on ? col::TEXT : col::DIM, lgfx::middle_left);
        g.text(230, y + 10, sub[i], &F::Font0, col::FAINT, lgfx::middle_right);
    }
    // level and XP
    int span = Q.next_xp - Q.level_xp;
    int into = Q.xp - Q.level_xp;
    g.text(6, 120, GV_LEVEL_TITLES[Q.level], &F::Font0, col::YEL);
    char t[24];
    snprintf(t, sizeof t, "Lv %d  %u XP", Q.level + 1, Q.xp);
    g.text(6, 110, t, &F::Font0, col::DIM);
    g.round(80, 114, 156, 8, 4, col::CARD);
    if (span > 0) g.round(80, 114, 156 * into / span, 8, 4, col::YEL);
}

void draw_map(Gfx &g)
{
    const gv_quest_t &Q = quest::state();
    int l = Q.lesson;
    bool locked = l >= Q.unlocked;
    g.fill(0, 0, LCD_W, LCD_H, col::BG);
    g.fill(0, 0, LCD_W, 16, col::CARD);
    char t[48];
    snprintf(t, sizeof t, "Chapter %d: %s", GV_LESSON_CHAPTER[l] + 1, GV_CHAPTERS[GV_LESSON_CHAPTER[l]]);
    g.text(6, 8, t, &F::Font2, col::DIM, lgfx::middle_left);
    draw_beep(g, 8, 34, locked ? 1 : 0, false);
    snprintf(t, sizeof t, "%d. %s", l + 1, GV_LESSON_TITLES[l]);
    g.text(80, 30, t, &F::FreeSansBold9pt7b, locked ? col::FAINT : col::TEXT);
    for (int s = 0; s < 3; s++) {
        int x = 86 + s * 18;
        bool on = s < quest::stars(l);
        uint16_t c = on ? col::YEL : col::CARD2;
        g.tri(x, 52, x + 6, 64, x - 6, 64, c);
        g.tri(x - 7, 56, x + 7, 56, x, 68, c);
    }
    g.text(80, 82, locked ? "Finish the lesson before" : quest::stars(l) ? "Play again for more stars" : "A new lesson!", &F::Font0, col::DIM);
    if (locked) g.text(80, 94, "to open this one.", &F::Font0, col::DIM);
    g.fill(0, 119, LCD_W, 16, col::CARD);
    g.text(LCD_W / 2, 127, locked ? ", . choose   ` home" : "Enter start   , . choose   ` home", &F::Font0, col::FAINT, lgfx::middle_center);
}

void draw_coach(Gfx &g)
{
    const gv_quest_t &Q = quest::state();
    g.fill(0, 0, LCD_W, LCD_H, col::BG);
    // header: lesson and step dots
    g.fill(0, 0, LCD_W, 15, col::CARD);
    char t[48];
    if (Q.mode == QM_CHALLENGE) snprintf(t, sizeof t, "Copy That Beat  Lv %d", Q.lesson + 1);
    else snprintf(t, sizeof t, "%d. %s", Q.lesson + 1, GV_LESSON_TITLES[Q.lesson]);
    g.text(5, 7, t, &F::Font0, col::TEXT, lgfx::middle_left);
    if (Q.mode == QM_LESSON)
        for (int i = 0; i < Q.nsteps; i++)
            g.circle(LCD_W - 8 - (Q.nsteps - 1 - i) * 9, 7, 3, i < Q.step ? col::GRN : i == Q.step ? col::YEL : col::CARD2);
    const char *text = quest::coach_text();
    bool typing = draw_bubble(g, 78, 20, 158, 66, text);
    draw_beep(g, 6, 32, 0, typing || (Q.phase == QP_TALK && false));
    // goal / next bar
    if (Q.phase == QP_TALK && Q.mode == QM_LESSON) {
        g.round(78, 92, 158, 20, 6, col::CARD);
        g.text(157, 102, typing ? "..." : "Enter: next", &F::Font2, typing ? col::FAINT : col::GRN, lgfx::middle_center);
    } else if (Q.goal[0]) {
        g.round(2, 92, LCD_W - 4, 22, 6, col::CARD);
        g.round(2, 92, (LCD_W - 4) * Q.progress / 100, 22, 6, dim(col::GRN, 45));
        g.text(LCD_W / 2, 103, Q.goal, &F::Font0, col::TEXT, lgfx::middle_center);
    }
    const char *keys = Q.mode == QM_CHALLENGE ? (Q.phase == QP_BUILD ? "Enter check  Tab hint  L listen  ` menu" : "listening...  ` menu")
                                              : "Tab hint   ` menu";
    g.text(LCD_W / 2, 127, keys, &F::Font0, col::FAINT, lgfx::middle_center);
}

void draw_done(Gfx &g)
{
    const gv_quest_t &Q = quest::state();
    g.fill(0, 0, LCD_W, LCD_H, col::BG);
    draw_beep(g, 6, 30, Q.stars ? 2 : 1, false);
    bool typing = draw_bubble(g, 78, 8, 158, 66, quest::coach_text()[0] ? quest::coach_text() : Q.goal);
    char t[32];
    snprintf(t, sizeof t, "+%u XP", Q.xp_gain);
    g.text(80, 84, t, &F::FreeSansBold9pt7b, col::YEL);
    for (int s = 0; s < 3; s++) {
        int x = 172 + s * 22;
        uint16_t c = s < Q.stars ? col::YEL : col::CARD2;
        g.tri(x, 80, x + 7, 94, x - 7, 94, c);
        g.tri(x - 8, 85, x + 8, 85, x, 99, c);
    }
    if (Q.unlock[0]) g.text(80, 106, Q.unlock, &F::Font0, col::GRN);
    g.text(LCD_W / 2, 127, typing ? "" : "Enter: continue   ` map", &F::Font0, col::FAINT, lgfx::middle_center);
}

int home_sel() { return s_home_sel; }
void home_move(int d) { s_home_sel = (s_home_sel + 3 + d) % 3; }

}  // namespace qui
