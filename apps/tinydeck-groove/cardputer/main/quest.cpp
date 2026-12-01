// Beat Quest: the guided game. Lessons are short scripts of steps: Beep (the coach on the
// Cardputer) says something, and either you press Enter, or a goal is checked live against the
// song (pads placed, a knob turned, the filter dropped...). The CYD shows the goal, glowing ghost
// pads where to tap, and dims everything you don't need yet. Stars, XP and levels, and new styles
// unlock as you go. "Copy That Beat" is the endless challenge: hear a beat, rebuild it.
#include "quest.h"
#include "song.h"
#include "gen.h"
#include "wire.h"
#include "engine.h"
#include "hw.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_random.h"
#include "esp_log.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <initializer_list>

namespace quest {
namespace {

using song::S;

enum Goal : uint8_t {
    G_TALK, G_PLAY, G_TARGETS, G_HOLD, G_ADD, G_DICE, G_MUTE, G_UNMUTE, G_SELECT, G_KNOB,
    G_VIEW, G_FXDROP, G_COPYKEYS, G_REC, G_PATB, G_CHAIN, G_SAVE,
};

struct Step {
    const char *say;
    const char *goal;
    Goal kind;
    uint8_t track;
    uint16_t mask;          // G_TARGETS: steps
    const int8_t *notes;    // G_TARGETS on a melodic track: the degree for each step
    uint8_t n;              // G_ADD count, G_KNOB param, G_COPYKEYS rounds, G_REC notes, G_VIEW view, G_DICE count
    uint8_t hl;
    uint8_t tracks;         // touchable tracks during this step (0 = all)
    uint8_t views;          // views allowed (0 = keep the lesson's)
};

struct Lesson {
    uint8_t style, bpm;
    void (*setup)();
    const Step *steps;
    uint8_t nsteps;
    uint8_t views;
    const char *outro;
    const char *unlock;     // shown on the reward screen
};

constexpr uint8_t DRUMS = 0x1F;
inline uint16_t bits(std::initializer_list<int> l) { uint16_t m = 0; for (int s : l) m |= 1 << s; return m; }

// ---------------------------------------------------------------- lesson setups
void clear_all() { memset(S.pat[0], 0, sizeof S.pat[0]); S.g.pattern = S.g.next = 0; S.g.mute = S.g.solo = 0; S.g.chain = 0; }
void put(int t, int s, uint8_t f = ST_ON, uint8_t n = 0) { S.pat[0][t][s] = {f, n}; }
void four_floor() { for (int s = 0; s < 16; s += 4) put(TR_KICK, s); }
void offbeat_hats() { for (int s = 2; s < 16; s += 4) put(TR_HAT, s); }
void backbeat() { put(TR_SNARE, 4); put(TR_SNARE, 12); }
void basic() { four_floor(); offbeat_hats(); backbeat(); }
void chords_I_VI() { put(TR_CHORD, 0, ST_ON, 0); put(TR_CHORD, 8, ST_ON, 5); }

void su_hello() { clear_all(); four_floor(); offbeat_hats(); S.g.playing = 0; }
void su_kick() { clear_all(); offbeat_hats(); S.g.playing = 1; }
void su_snare() { clear_all(); four_floor(); offbeat_hats(); S.g.playing = 1; }
void su_hats() { clear_all(); four_floor(); backbeat(); S.g.playing = 1; }
void su_basic() { clear_all(); basic(); S.g.playing = 1; }
void su_dice() { clear_all(); basic(); S.g.playing = 1; }
void su_mute() { clear_all(); gen::pattern(0); S.g.playing = 1; }
void su_claps() { clear_all(); four_floor(); offbeat_hats(); backbeat(); S.g.playing = 1; }
void su_knob() { clear_all(); gen::pattern(0); S.g.sel = TR_SNARE; S.g.playing = 1; }
void su_drop() { clear_all(); gen::pattern(0); S.g.playing = 1; }
void su_bass() { clear_all(); basic(); chords_I_VI(); S.g.sel = TR_BASS; S.g.playing = 1; }
void su_keys() { clear_all(); S.g.sel = TR_LEAD; S.g.playing = 0; }
void su_chords() { clear_all(); basic(); S.g.sel = TR_CHORD; S.g.playing = 1; }
void su_rec() { clear_all(); basic(); chords_I_VI(); put(TR_BASS, 0, ST_ON, 0); put(TR_BASS, 8, ST_ON, 5); S.g.sel = TR_LEAD; S.g.playing = 1; S.g.rec = 0; }
void su_patb() { clear_all(); gen::pattern(0); memset(S.pat[1], 0, sizeof S.pat[1]); S.g.playing = 1; }
void su_chain() { su_patb(); memcpy(S.pat[1], S.pat[0], sizeof S.pat[0]); gen::track(1, TR_HAT); gen::track(1, TR_LEAD); }

const int8_t BASS_NOTES[16] = {0, 0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 5, 0, 0, 0, 0};
const int8_t CHORD_NOTES[16] = {0, 0, 0, 0, 0, 0, 0, 0, 5, 0, 0, 0, 0, 0, 0, 0};

// ---------------------------------------------------------------- the lessons
#define TALK(t) {t, nullptr, G_TALK, 0, 0, nullptr, 0, HL_NONE, 0, 0}
const Step L0[] = {
    TALK("Hi! I'm Beep.\nLet's make beats\ntogether!"),
    TALK("I live on this little\nscreen. The big screen\nis your beat pad."),
    {"First, let's hear\nsomething. Press SPACE\nor the green play button.", "Press play: SPACE or the green button", G_PLAY, 0, 0, nullptr, 0, HL_PLAY, 0, 0},
    TALK("Hear that? Each lit\npad is a sound. They\nplay left to right."),
};
const Step L1[] = {
    TALK("The KICK is the\nheartbeat of a beat.\nThe deep BOOM."),
    {"Tap the 4 glowing pads\nin the KICK row on the\nbig screen.", "Tap the 4 glowing KICK pads", G_TARGETS, TR_KICK, bits({0, 4, 8, 12}), nullptr, 0, HL_GRID, 1 << TR_KICK, 0},
    TALK("Four on the floor!\nThe pulse of house\nmusic."),
};
const Step L2[] = {
    TALK("The SNARE is the\ncrack that answers\nthe kick."),
    {"Tap the 2 glowing\nSNARE pads.", "Tap the 2 glowing SNARE pads", G_TARGETS, TR_SNARE, bits({4, 12}), nullptr, 0, HL_GRID, 1 << TR_SNARE, 0},
    TALK("Boom, crack, boom,\ncrack. That's a real\nbeat now!"),
};
const Step L3[] = {
    TALK("HI-HATS are the\ntss tss. They keep\nthe groove moving."),
    {"Tap the 4 glowing\nHAT pads.", "Tap the 4 glowing HAT pads", G_TARGETS, TR_HAT, bits({2, 6, 10, 14}), nullptr, 0, HL_GRID, 1 << TR_HAT, 0},
    {"Now HOLD a hat pad\nfor a second: it gets\nlouder. Hold more: rolls!", "Hold a HAT pad for a second", G_HOLD, TR_HAT, 0, nullptr, 0, HL_GRID, 1 << TR_HAT, 0},
    TALK("Trrrr! Rolls are how\ntrap hats do that\nfast flutter."),
};
const Step L4[] = {
    TALK("Now YOU decide.\nThere are no wrong\nanswers."),
    {"Add 4 more pads\nanywhere in the drum\nrows. Listen as you go!", "Add 4 pads of your own", G_ADD, 0, 0, nullptr, 4, HL_GRID, DRUMS, 0},
    TALK("That sounds like YOU.\nYou just made your\nfirst beat!"),
};
const Step L5[] = {
    TALK("Stuck for ideas?\nI can help with that."),
    {"Press G0 (the side\nbutton) or N for a\nbrand new beat.", "Roll the dice: G0 or N", G_DICE, 0, 0, nullptr, 1, HL_NONE, 0, 0},
    {"Every roll fits the\nstyle. Roll 2 more and\nkeep one you like.", "Roll 2 more times", G_DICE, 0, 0, nullptr, 2, HL_NONE, 0, 0},
};
const Step L6[] = {
    TALK("DJs build energy by\ntaking sounds away,\nthen back."),
    {"HOLD the word KICK\non the big screen to\nmute it (or Shift+1).", "Hold KICK's name to mute it", G_MUTE, TR_KICK, 0, nullptr, 0, HL_LABELS, 0, 0},
    {"Feel the tension?\nNow hold KICK again\nto bring it back!", "Hold KICK again: the drop!", G_UNMUTE, TR_KICK, 0, nullptr, 0, HL_LABELS, 0, 0},
    TALK("That's a DROP.\nCrowds go wild\nfor that."),
};
const Step L7[] = {
    TALK("Stack a CLAP on the\nsnare for a fatter\nhit."),
    {"Tap the 2 glowing\nCLAP pads.", "Tap the 2 glowing CLAP pads", G_TARGETS, TR_CLAP, bits({4, 12}), nullptr, 0, HL_GRID, 1 << TR_CLAP, 0},
    {"Ghost notes are soft\nextra snares. Tap the\n2 glowing ones.", "Add the 2 ghost SNARE pads", G_TARGETS, TR_SNARE, bits({7, 14}), nullptr, 0, HL_GRID, 1 << TR_SNARE, 0},
    TALK("Hear the swing they\nadd? Little details\nmake a groove."),
};
const Step L8[] = {
    TALK("Every sound has KNOBS.\nThey're on my screen,\nnext to me."),
    {"Press 1 to pick\nthe KICK.", "Press 1 to select the KICK", G_SELECT, TR_KICK, 0, nullptr, 0, HL_NONE, 0, 0},
    {"Hold Fn, press ; or .\nto turn DECAY. Make\nthe kick boom longer!", "Turn KICK DECAY: Fn + ; or .", G_KNOB, TR_KICK, 0, nullptr, 1, HL_NONE, 0, 0},
    TALK("Fn + , or / picks\nother knobs. Shape\nany sound you like!"),
};
const Step L9[] = {
    TALK("Time for a DJ trick!\nOpen FX on the big\nscreen (top right)."),
    {"Tap FX at the top\nright of the big\nscreen.", "Tap the FX tab", G_VIEW, 0, 0, nullptr, 2, HL_TAB_FX, 0, 0},
    {"Slide LEFT and hold\n2 seconds: it goes\nmuffled... then let go!", "Hold left 2 seconds, then let go!", G_FXDROP, 0, 0, nullptr, 0, HL_FX_PAD, 0, 0},
    TALK("BOOM! A filter drop.\nPure dancefloor\nmagic."),
};
const Step L10[] = {
    TALK("BASS plays NOTES,\nnot just hits. Let's\nwrite a bass line."),
    {"Tap NOTE at the top\nof the big screen.", "Tap the NOTE tab", G_VIEW, 0, 0, nullptr, 1, HL_TAB_NOTE, 0, 0},
    {"Rows are notes, all\nin key. Tap the 4\nglowing notes.", "Tap the 4 glowing notes", G_TARGETS, TR_BASS, bits({0, 3, 8, 11}), BASS_NOTES, 0, HL_GRID, 1 << TR_BASS, 0},
    TALK("Bass follows the\nchords. That's why\nit sounds so right."),
};
const Step L11[] = {
    TALK("Your keyboard is a\npiano! A S D F G H J\nK L are the notes."),
    {"I'll play a little\ntune. Play it back\non the keys!", "Copy Beep's tune on the keys", G_COPYKEYS, TR_LEAD, 0, nullptr, 3, HL_NONE, 0, 0},
    TALK("Great ear! Musicians\npractise exactly\nlike this."),
};
const Step L12[] = {
    TALK("CHORDS are notes\nplayed together. They\nset the mood."),
    {"In NOTE, tap the 2\nglowing chords:\nI, then VI.", "Place chord I, then VI", G_TARGETS, TR_CHORD, bits({0, 8}), CHORD_NOTES, 0, HL_GRID, 1 << TR_CHORD, 0},
    TALK("Happy or sad? Chords\ndecide. Try other\nrows another time!"),
};
const Step L13[] = {
    TALK("Let's record a melody\nwhile the beat plays."),
    {"Press ENTER to record,\nthen play 6 notes on\nthe keys with the beat.", "Record 6 notes: Enter, then play", G_REC, TR_LEAD, 0, nullptr, 6, HL_NONE, 0, 0},
    TALK("Your notes snap to\nthe beat. Press Enter\nto stop recording."),
};
const Step L14[] = {
    TALK("Songs need changes.\nYou have 8 patterns,\nA to H."),
    {"Press C to copy A,\n. to go to B, V to\npaste. Then edit 2 pads.", "C copy, . to B, V paste, edit 2", G_PATB, 0, 0, nullptr, 0, HL_PATTERNS, 0, 0},
    TALK("Now A and B are\ntwo parts of your\nsong."),
};
const Step L15[] = {
    TALK("CHAIN plays your\npatterns in turn,\nlike a song."),
    {"Press ` (top left key)\nfor the menu, then set\nChain to A-B.", "Menu: ` , then Chain A-B", G_CHAIN, 0, 0, nullptr, 0, HL_NONE, 0, 0},
    {"Last thing: save\nyour song! Press\nCtrl + S.", "Save: Ctrl + S", G_SAVE, 0, 0, nullptr, 0, HL_NONE, 0, 0},
    TALK("You finished Beat\nQuest! You're a real\nproducer now."),
};

#define N(a) (uint8_t)(sizeof a / sizeof a[0])
const Lesson LESSONS[GV_LESSONS] = {
    {STYLE_HOUSE, 118, su_hello, L0, N(L0), VIEW_BEAT, "You pressed play.\nEvery producer\nstarts right here!", nullptr},
    {STYLE_HOUSE, 118, su_kick, L1, N(L1), VIEW_BEAT, "Kick: done.\nOn to the snare!", nullptr},
    {STYLE_HOUSE, 118, su_snare, L2, N(L2), VIEW_BEAT, "Kick and snare:\nthe two pillars\nof every beat.", nullptr},
    {STYLE_HOUSE, 120, su_hats, L3, N(L3), VIEW_BEAT, "Hats and rolls.\nYour beat is alive!", nullptr},
    {STYLE_HOUSE, 120, su_basic, L4, N(L4), VIEW_BEAT, "Chapter 1 done!\nYou unlocked the\nLo-fi style.", "Lo-fi style"},
    {STYLE_HOUSE, 122, su_dice, L5, N(L5), VIEW_BEAT, "Dice: never run out\nof ideas again.", nullptr},
    {STYLE_HOUSE, 124, su_mute, L6, N(L6), VIEW_BEAT, "Mutes and drops:\nyou're performing!", nullptr},
    {STYLE_LOFI, 86, su_claps, L7, N(L7), VIEW_BEAT, "Layers and ghosts:\npro moves.", nullptr},
    {STYLE_LOFI, 86, su_knob, L8, N(L8), VIEW_BEAT | VIEW_MIX, "Knobs: every sound\nis yours to shape.", nullptr},
    {STYLE_HOUSE, 124, su_drop, L9, N(L9), VIEW_BEAT | VIEW_FX, "Chapter 2 done!\nTrap style and the\nFX pad are yours.", "Trap style + FX pad"},
    {STYLE_LOFI, 88, su_bass, L10, N(L10), VIEW_BEAT | VIEW_NOTE, "Bass lines:\nunlocked in your\nbrain forever.", nullptr},
    {STYLE_SYNTHWAVE, 100, su_keys, L11, N(L11), VIEW_BEAT, "What an ear!", nullptr},
    {STYLE_SYNTHWAVE, 100, su_chords, L12, N(L12), VIEW_BEAT | VIEW_NOTE, "Chords set the\nmood. Nice!", nullptr},
    {STYLE_SYNTHWAVE, 100, su_rec, L13, N(L13), VIEW_BEAT | VIEW_NOTE, "Chapter 3 done!\nSynthwave unlocked.", "Synthwave style"},
    {STYLE_HOUSE, 124, su_patb, L14, N(L14), VIEW_ALL, "Two patterns:\nthat's a song\ntaking shape.", nullptr},
    {STYLE_HOUSE, 124, su_chain, L15, N(L15), VIEW_ALL, "QUEST COMPLETE!\nChip style unlocked.\nYou're a producer!", "Chip style. All done!"},
};

// ---------------------------------------------------------------- progress
struct Progress {
    uint32_t magic;
    uint16_t xp;
    uint8_t stars[GV_LESSONS];
    uint8_t unlocked;          // lessons open
    uint8_t chall_level;
    uint8_t chall_best;
    uint8_t reserved[5];
};
constexpr uint32_t PMAGIC = 0x51545144;   // "DQTQ"
Progress P;
const uint16_t LEVELS[] = {0, 150, 400, 800, 1400, 2200, 60000};

gv_quest_t Q;
gv_quest_t s_sent;
bool s_map_dirty = true;
int s_lesson = -1, s_step = 0, s_hints = 0;
uint32_t s_step_t0;
// goal bookkeeping
int s_dice, s_saves, s_edits, s_recs, s_view = 0, s_snap = 0, s_drop = 0;
uint32_t s_drop_t;
int s_patb_edits;
// call & response
int8_t s_tune[8];
int s_tune_len, s_tune_pos, s_round, s_heard;
uint32_t s_tune_t;
bool s_tune_playing;
// challenge
gv_step_t s_target[GV_TRACKS][GV_STEPS], s_user[GV_TRACKS][GV_STEPS];
int s_listen_bars;
int s_last_step = -1;
bool s_from_challenge;   // the reward screen came from Copy That Beat: Continue plays the next one

// Progress lives in two places: flash (NVS) and a copy on the SD card. Either one is enough to
// bring it back, so a reflash that wipes NVS, or a missing card, loses nothing.
constexpr const char *SD_PROGRESS = "/sd/tinydeck/progress.bin";

void save_progress()
{
    bool nvs_ok = false, sd_ok = false;
    nvs_handle_t h;
    if (nvs_open("groove", NVS_READWRITE, &h) == ESP_OK) {
        nvs_ok = nvs_set_blob(h, "quest", &P, sizeof P) == ESP_OK && nvs_commit(h) == ESP_OK;
        nvs_close(h);
    }
    FILE *f = fopen("/sd/tinydeck/progress.tmp", "wb");
    if (f) {
        sd_ok = fwrite(&P, 1, sizeof P, f) == sizeof P;
        sd_ok = fclose(f) == 0 && sd_ok;
        if (sd_ok) { remove(SD_PROGRESS); sd_ok = rename("/sd/tinydeck/progress.tmp", SD_PROGRESS) == 0; }
    }
    ESP_LOGI("quest", "progress saved: %u XP, %d lessons open (flash %s, SD %s)", P.xp, P.unlocked, nvs_ok ? "ok" : "FAILED",
             sd_ok ? "ok" : "no card");
}

bool load_from(Progress *out, bool sd)
{
    Progress p = {};
    size_t n = sizeof p;
    bool ok = false;
    if (sd) {
        FILE *f = fopen(SD_PROGRESS, "rb");
        if (f) { ok = fread(&p, 1, sizeof p, f) == sizeof p; fclose(f); }
    } else {
        nvs_handle_t h;
        if (nvs_open("groove", NVS_READONLY, &h) == ESP_OK) {
            ok = nvs_get_blob(h, "quest", &p, &n) == ESP_OK && n == sizeof p;
            nvs_close(h);
        }
    }
    if (!ok || p.magic != PMAGIC) return false;
    *out = p;
    return true;
}

int level_of(int xp)
{
    int l = 0;
    while (l < 5 && xp >= LEVELS[l + 1]) l++;
    return l;
}

void fill_levels()
{
    Q.xp = P.xp;
    Q.level = (uint8_t)level_of(P.xp);
    Q.level_xp = LEVELS[Q.level];
    Q.next_xp = LEVELS[Q.level + 1];
    Q.unlocked = P.unlocked;
}

const Step *step() { return s_lesson >= 0 && s_lesson < GV_LESSONS ? &LESSONS[s_lesson].steps[s_step] : nullptr; }

int count_on(uint8_t tracks)
{
    int n = 0;
    for (int t = 0; t < GV_TRACKS; t++)
        if ((tracks >> t) & 1)
            for (int s = 0; s < GV_STEPS; s++) n += (S.pat[S.g.pattern][t][s].f & ST_ON) != 0;
    return n;
}

void send_ghost()
{
    uint8_t m[GV_TRACKS * 2 + GV_STEPS] = {};
    const Step *st = step();
    if (Q.mode == QM_LESSON && Q.phase == QP_TASK && st && st->kind == G_TARGETS) {
        m[st->track * 2] = (uint8_t)st->mask;
        m[st->track * 2 + 1] = (uint8_t)(st->mask >> 8);
        for (int s = 0; s < GV_STEPS; s++) m[GV_TRACKS * 2 + s] = (uint8_t)(st->notes ? st->notes[s] : 0);
    }
    wire::send_ghost(m, sizeof m);
}

void new_tune(int len)
{
    static const int8_t pool[] = {0, 1, 2, 3, 4, 4, 2, 0, 5, 4};
    s_tune_len = len;
    for (int i = 0; i < len; i++) s_tune[i] = pool[esp_random() % sizeof pool];
    s_tune[0] = 0;   // starts at home
}

void play_tune()
{
    s_tune_pos = 0;
    s_tune_t = hw::millis() + 500;
    s_tune_playing = true;
    s_heard = 0;
}

void begin_step()
{
    const Step *st = step();
    const Lesson &L = LESSONS[s_lesson];
    Q.step = (uint8_t)s_step;
    Q.nsteps = L.nsteps;
    Q.phase = st->kind == G_TALK ? QP_TALK : QP_TASK;
    Q.highlight = Q.phase == QP_TASK ? st->hl : (uint8_t)HL_NONE;
    Q.tracks = st->tracks ? st->tracks : 0xFF;
    Q.views = st->views ? st->views : L.views;
    Q.progress = 0;
    snprintf(Q.goal, sizeof Q.goal, "%s", st->goal ? st->goal : "");
    s_step_t0 = hw::millis();
    s_dice = s_saves = s_edits = s_recs = s_patb_edits = 0;
    s_drop = 0;
    s_snap = st->kind == G_KNOB ? S.prm[st->track][st->n] : count_on(DRUMS);
    if (st->kind == G_COPYKEYS) {
        s_round = 0;
        new_tune(3);
        play_tune();
    }
    send_ghost();
}

void finish_lesson()
{
    const Lesson &L = LESSONS[s_lesson];
    int stars = s_hints == 0 ? 3 : s_hints <= 2 ? 2 : 1;
    bool first = P.stars[s_lesson] == 0;
    int gain = first ? 50 + 25 * stars : (stars > P.stars[s_lesson] ? 25 * (stars - P.stars[s_lesson]) : 10);
    if (stars > P.stars[s_lesson]) P.stars[s_lesson] = (uint8_t)stars;
    if (P.unlocked < s_lesson + 2 && s_lesson + 1 < GV_LESSONS) P.unlocked = (uint8_t)(s_lesson + 2);
    if (s_lesson + 1 == GV_LESSONS) P.unlocked = GV_LESSONS;
    P.xp = (uint16_t)(P.xp + gain);
    save_progress();
    Q.mode = QM_DONE;
    Q.stars = (uint8_t)stars;
    Q.xp_gain = (uint16_t)gain;
    snprintf(Q.goal, sizeof Q.goal, "%s", GV_LESSON_TITLES[s_lesson]);
    snprintf(Q.unlock, sizeof Q.unlock, "%s", first && L.unlock ? L.unlock : "");
    Q.highlight = HL_NONE;
    fill_levels();
    s_map_dirty = true;
    S.g.rec = 0;
    song::changed_global();
    engine::play_live(TR_LEAD, 7, 120);   // a little fanfare starts on the CYD's celebration
    send_ghost();
}

void next_step()
{
    s_step++;
    if (s_step >= LESSONS[s_lesson].nsteps) finish_lesson();
    else begin_step();
}

// ---------------------------------------------------------------- challenge: Copy That Beat
void challenge_new()
{
    int lvl = P.chall_level;
    uint8_t tracks = lvl == 0 ? (1 << TR_KICK) : lvl == 1 ? (1 << TR_KICK | 1 << TR_SNARE)
                   : lvl < 4 ? (1 << TR_KICK | 1 << TR_SNARE | 1 << TR_HAT) : (1 << TR_KICK | 1 << TR_SNARE | 1 << TR_HAT | 1 << TR_CLAP);
    static const uint8_t styles[] = {STYLE_HOUSE, STYLE_LOFI, STYLE_TRAP, STYLE_SYNTHWAVE, STYLE_CHIP};
    int unlocked = 1 + (P.unlocked > 5) + (P.unlocked > 10) + (P.unlocked > 14) + (P.unlocked >= GV_LESSONS && P.stars[GV_LESSONS - 1]);
    song::apply_style(styles[esp_random() % unlocked], false);
    clear_all();
    memset(S.pat[0], 0, sizeof S.pat[0]);
    for (int t = 0; t < GV_TRACKS; t++)
        if ((tracks >> t) & 1) gen::track(0, t);
    // keep the first levels easy to hear: plain hits, no rolls or chance
    for (int t = 0; t < GV_TRACKS; t++)
        for (int s = 0; s < GV_STEPS; s++) {
            gv_step_t &x = S.pat[0][t][s];
            if (lvl < 3) x.f &= (uint8_t)(ST_ON | ST_ACCENT);
            x.f &= (uint8_t)~ST_CHANCE;
        }
    memcpy(s_target, S.pat[0], sizeof s_target);
    memset(s_user, 0, sizeof s_user);
    Q.mode = QM_CHALLENGE;
    Q.lesson = (uint8_t)lvl;
    Q.tracks = tracks;
    Q.views = VIEW_BEAT;
    Q.highlight = HL_NONE;
    Q.phase = QP_LISTEN;
    snprintf(Q.goal, sizeof Q.goal, "Listen carefully...");
    s_listen_bars = 0;
    s_last_step = -1;
    S.g.playing = 1;
    engine::rewind();
    song::changed_global();
    wire::send_pattern(0);
    send_ghost();
}

void challenge_build()
{
    memcpy(S.pat[0], s_user, sizeof s_user);
    Q.phase = QP_BUILD;
    snprintf(Q.goal, sizeof Q.goal, "Rebuild it! Then tap CHECK (Enter)");
    wire::send_pattern(0);
}

}  // namespace

// ================================================================ API
void init()
{
    memset(&P, 0, sizeof P);
    Progress a, b;
    bool fa = load_from(&a, false), fb = load_from(&b, true);
    if (fa && fb) P = a.xp >= b.xp ? a : b;   // keep whichever went further
    else if (fa) P = a;
    else if (fb) P = b;
    if (P.magic != PMAGIC) { P.magic = PMAGIC; P.unlocked = 1; }
    ESP_LOGI("quest", "progress loaded: %u XP, %d lessons open (flash %s, SD %s)", P.xp, P.unlocked, fa ? "yes" : "no", fb ? "yes" : "no");
    if (!fa || !fb) save_progress();   // put it back where it is missing (also writes a fresh start once)
    memset(&Q, 0, sizeof Q);
    Q.mode = QM_HOME;
    Q.views = VIEW_ALL;
    Q.tracks = 0xFF;
    fill_levels();
}

const gv_quest_t &state() { return Q; }
int mode() { return Q.mode; }
uint8_t stars(int i) { return i >= 0 && i < GV_LESSONS ? P.stars[i] : 0; }
int challenge_level() { return P.chall_level; }

bool style_unlocked(int s)
{
    switch (s) {
        case STYLE_HOUSE: return true;
        case STYLE_LOFI: return P.unlocked > 5;
        case STYLE_TRAP: return P.unlocked > 10;
        case STYLE_SYNTHWAVE: return P.unlocked > 14;
        default: return P.unlocked >= GV_LESSONS && P.stars[GV_LESSONS - 1] > 0;
    }
}

void go(int m)
{
    s_from_challenge = false;
    if (Q.mode == QM_CHALLENGE && Q.phase == QP_LISTEN) memcpy(S.pat[0], s_user, sizeof s_user);
    S.g.rec = 0;
    if (m == QM_CHALLENGE) { challenge_new(); return; }
    Q.mode = (uint8_t)m;
    Q.phase = QP_TALK;
    Q.highlight = HL_NONE;
    Q.views = VIEW_ALL;
    Q.tracks = 0xFF;
    Q.goal[0] = 0;
    if (m == QM_MAP) {
        Q.lesson = (uint8_t)(P.unlocked > 0 ? P.unlocked - 1 : 0);
        if (Q.lesson >= GV_LESSONS) Q.lesson = GV_LESSONS - 1;
        S.g.playing = 0;
        song::changed_global();
    }
    if (m == QM_HOME) { S.g.playing = 0; song::changed_global(); }
    s_lesson = -1;
    s_map_dirty = true;
    fill_levels();
    send_ghost();
}

void map_move(int d)
{
    int l = Q.lesson + d;
    if (l < 0) l = 0;
    if (l >= GV_LESSONS) l = GV_LESSONS - 1;
    Q.lesson = (uint8_t)l;
}

void start(int lesson)
{
    if (lesson < 0 || lesson >= GV_LESSONS || lesson >= P.unlocked) return;
    const Lesson &L = LESSONS[lesson];
    s_lesson = lesson;
    s_step = 0;
    s_hints = 0;
    song::apply_style(L.style, false);
    S.g.bpm = L.bpm;
    S.g.swing = L.style == STYLE_LOFI ? 30 : 6;
    S.g.rec = 0;
    L.setup();
    if (S.g.playing) engine::rewind();
    Q.mode = QM_LESSON;
    Q.lesson = (uint8_t)lesson;
    wire::send_all();
    begin_step();
}

const char *coach_text()
{
    static char buf[160];
    switch (Q.mode) {
        case QM_LESSON: {
            const Step *st = step();
            if (st && st->kind == G_COPYKEYS) {
                if (s_tune_playing) return "Listen...";
                snprintf(buf, sizeof buf, "Your turn! Play %d\nnotes on A S D F G...\n(round %d of %d)", s_tune_len, s_round + 1, st->n);
                return buf;
            }
            return st ? st->say : "";
        }
        case QM_DONE: return s_lesson >= 0 ? LESSONS[s_lesson].outro : "";
        case QM_CHALLENGE:
            if (Q.phase == QP_LISTEN) return "Listen to my beat...\nRemember where the\nhits land!";
            return "Rebuild my beat on\nthe big screen. Enter\nto check, Tab = hint.";
        default: return "";
    }
}

bool talking() { return Q.mode == QM_LESSON && Q.phase == QP_TALK; }

void next()
{
    switch (Q.mode) {
        case QM_LESSON:
            if (Q.phase == QP_TALK) next_step();
            break;
        case QM_DONE:
            if (s_from_challenge) { s_from_challenge = false; challenge_new(); }   // next level, or a retry
            else if (s_lesson >= 0 && s_lesson + 1 < GV_LESSONS && s_lesson + 1 < P.unlocked) start(s_lesson + 1);
            else go(QM_MAP);
            break;
        default: break;
    }
}

void hint()
{
    if (Q.mode == QM_CHALLENGE && Q.phase == QP_BUILD) {   // place one missing hit
        for (int t = 0; t < GV_TRACKS; t++)
            for (int s = 0; s < GV_STEPS; s++)
                if ((s_target[t][s].f & ST_ON) && !(S.pat[0][t][s].f & ST_ON)) {
                    song::set_step(t, s, s_target[t][s]);
                    s_hints++;
                    wire::toast("hint: one hit placed");
                    return;
                }
        return;
    }
    const Step *st = step();
    if (Q.mode != QM_LESSON || Q.phase != QP_TASK || !st) return;
    s_hints++;
    if (st->kind == G_TARGETS) {
        for (int s = 0; s < GV_STEPS; s++) {
            if (!((st->mask >> s) & 1)) continue;
            const gv_step_t &x = S.pat[S.g.pattern][st->track][s];
            uint8_t want = (uint8_t)(st->notes ? st->notes[s] : 0);
            if (!(x.f & ST_ON) || (st->notes && x.n != want)) {
                gv_step_t v = {ST_ON, want};
                song::set_step(st->track, s, v);
                wire::toast("Beep placed one for you");
                return;
            }
        }
    } else if (st->kind == G_COPYKEYS) {
        play_tune();
    } else {
        wire::toast(st->goal);
    }
}

void on_event(int ev, int arg)
{
    switch (ev) {
        case EV_DICE: s_dice++; break;
        case EV_SAVE: s_saves++; break;
        case EV_EDIT: s_edits++; if (S.g.pattern == 1) s_patb_edits++; break;
        case EV_REC: s_recs++; break;
        case EV_VIEW: s_view = arg; break;
        case EV_NOTE: {
            const Step *st = step();
            if (Q.mode != QM_LESSON || Q.phase != QP_TASK || !st || st->kind != G_COPYKEYS || s_tune_playing) break;
            if (arg % 7 == ((s_tune[s_heard] % 7) + 7) % 7) {
                s_heard++;
                Q.progress = (uint8_t)((s_round * 100 + s_heard * 100 / s_tune_len) / st->n);
                if (s_heard >= s_tune_len) {
                    s_round++;
                    if (s_round >= st->n) { next_step(); break; }
                    wire::toast("Yes! Next one...");
                    new_tune(3 + s_round);
                    play_tune();
                }
            } else {
                wire::toast("Almost! Listen again");
                play_tune();
            }
            break;
        }
    }
}

void check()
{
    if (Q.mode != QM_CHALLENGE || Q.phase != QP_BUILD) return;
    int hit = 0, want = 0, extra = 0;
    for (int t = 0; t < GV_TRACKS; t++)
        for (int s = 0; s < GV_STEPS; s++) {
            bool a = s_target[t][s].f & ST_ON, b = S.pat[0][t][s].f & ST_ON;
            want += a;
            hit += a && b;
            extra += b && !a;
        }
    int acc = want ? (hit * 100) / (want + extra) : 0;
    acc -= s_hints * 5;
    if (acc < 0) acc = 0;
    int stars = acc >= 95 ? 3 : acc >= 75 ? 2 : acc >= 50 ? 1 : 0;
    int gain = stars * (20 + 10 * P.chall_level);
    P.xp = (uint16_t)(P.xp + gain);
    if (stars >= 2 && P.chall_level < 9) P.chall_level++;
    if (acc > P.chall_best) P.chall_best = (uint8_t)acc;
    save_progress();
    Q.mode = QM_DONE;
    Q.stars = (uint8_t)stars;
    Q.xp_gain = (uint16_t)gain;
    snprintf(Q.goal, sizeof Q.goal, "Copy That Beat: %d%%", acc);
    snprintf(Q.unlock, sizeof Q.unlock, stars >= 2 ? "Next level unlocked" : stars ? "Get 2 stars to level up" : "So close: try again!");
    s_lesson = -1;
    s_hints = 0;
    s_from_challenge = true;
    fill_levels();
    // show the answer: the target replaces your grid on the CYD
    memcpy(S.pat[0], s_target, sizeof s_target);
    wire::send_pattern(0);
}

void listen_again()
{
    if (Q.mode != QM_CHALLENGE || Q.phase != QP_BUILD) return;
    memcpy(s_user, S.pat[0], sizeof s_user);
    memcpy(S.pat[0], s_target, sizeof s_target);
    Q.phase = QP_LISTEN;
    snprintf(Q.goal, sizeof Q.goal, "Listen again...");
    s_listen_bars = 0;
    s_last_step = -1;
    S.g.playing = 1;
    engine::rewind();
    song::changed_global();
    wire::send_pattern(0);
}

void tick()
{
    uint32_t now = hw::millis();
    const Step *st = step();
    // ---- live goal checks
    if (Q.mode == QM_LESSON && Q.phase == QP_TASK && st) {
        bool done = false;
        int prog = 0;
        switch (st->kind) {
            case G_PLAY: done = S.g.playing; break;
            case G_TARGETS: {
                int ok = 0, n = 0;
                for (int s = 0; s < GV_STEPS; s++) {
                    if (!((st->mask >> s) & 1)) continue;
                    n++;
                    const gv_step_t &x = S.pat[S.g.pattern][st->track][s];
                    if ((x.f & ST_ON) && (!st->notes || x.n == st->notes[s])) ok++;
                }
                prog = n ? ok * 100 / n : 0;
                done = ok == n;
                break;
            }
            case G_HOLD:
                for (int s = 0; s < GV_STEPS; s++) {
                    const gv_step_t &x = S.pat[S.g.pattern][st->track][s];
                    if ((x.f & ST_ON) && (x.f & (ST_ACCENT | ST_RATCHET))) done = true;
                }
                break;
            case G_ADD: {
                int added = count_on(DRUMS) - s_snap;
                prog = added * 100 / st->n;
                done = added >= st->n;
                break;
            }
            case G_DICE: prog = s_dice * 100 / st->n; done = s_dice >= st->n; break;
            case G_MUTE: done = (S.g.mute >> st->track) & 1; break;
            case G_UNMUTE: done = !((S.g.mute >> st->track) & 1); break;
            case G_SELECT: done = S.g.sel == st->track; break;
            case G_KNOB: {
                int d = abs((int)S.prm[st->track][st->n] - s_snap);
                prog = d * 100 / 24;
                done = d >= 24;
                break;
            }
            case G_VIEW: done = s_view == st->n; break;
            case G_FXDROP:
                if (s_drop == 0 && S.g.fx_down && S.g.fx_x < 35) { s_drop = 1; s_drop_t = now; }
                if (s_drop == 1) {
                    if (!S.g.fx_down || S.g.fx_x >= 35) s_drop = 0;
                    else if (now - s_drop_t >= 2000) s_drop = 2;
                    prog = s_drop == 1 ? (int)((now - s_drop_t) / 25) : 0;
                }
                if (s_drop == 2) { prog = 100; done = !S.g.fx_down; }
                break;
            case G_COPYKEYS:
                if (s_tune_playing && (int32_t)(now - s_tune_t) >= 0) {
                    if (s_tune_pos < s_tune_len) {
                        engine::play_live(TR_LEAD, s_tune[s_tune_pos], 100);
                        s_tune_pos++;
                        s_tune_t = now + 420;
                    } else s_tune_playing = false;
                }
                prog = Q.progress;
                break;
            case G_REC: prog = s_recs * 100 / st->n; done = s_recs >= st->n; break;
            case G_PATB: {
                bool any = false;
                for (int t = 0; t < GV_TRACKS; t++) for (int s = 0; s < GV_STEPS; s++) any |= (S.pat[1][t][s].f & ST_ON) != 0;
                prog = S.g.pattern == 1 ? (any ? 50 + s_patb_edits * 25 : 25) : 0;
                done = S.g.pattern == 1 && any && s_patb_edits >= 2;
                break;
            }
            case G_CHAIN: done = S.g.chain > 0; break;
            case G_SAVE: done = s_saves > 0; break;
            default: break;
        }
        Q.progress = (uint8_t)(prog > 100 ? 100 : prog < 0 ? 0 : prog);
        if (done && now - s_step_t0 > 400) {
            Q.progress = 100;
            wire::toast("Nice!");
            next_step();
        }
    }
    // ---- challenge: count the listening bars
    if (Q.mode == QM_CHALLENGE && Q.phase == QP_LISTEN) {
        int s = engine::current_step();
        if (s == 0 && s_last_step != 0 && s_last_step != -1) s_listen_bars++;
        s_last_step = s;
        Q.progress = (uint8_t)((s_listen_bars * 16 + (s < 0 ? 0 : s)) * 100 / 32);
        if (s_listen_bars >= 2) challenge_build();
    }
    // ---- tell the CYD what changed
    if (s_map_dirty) {
        s_map_dirty = false;
        wire::send_map(P.stars, GV_LESSONS);
    }
    if (memcmp(&Q, &s_sent, sizeof Q)) {
        static uint32_t last = 0;
        if (now - last >= 40) {
            last = now;
            s_sent = Q;
            wire::send_quest(Q);
        }
    }
}

void resend()
{
    s_map_dirty = true;
    memset(&s_sent, 0xFF, sizeof s_sent);
    send_ghost();
}

}  // namespace quest

#ifdef GROOVE_HOST_TEST
// Host tests only: what the current goal wants, so a simulated player can do it.
namespace quest {
int debug_kind() { const auto *st = step(); return st ? st->kind : -1; }
int debug_track() { const auto *st = step(); return st ? st->track : -1; }
int debug_n() { const auto *st = step(); return st ? st->n : -1; }
const int8_t *debug_tune(int *len, bool *playing) { *len = s_tune_len; *playing = s_tune_playing; return s_tune; }
int debug_heard() { return s_heard; }
}
#endif
