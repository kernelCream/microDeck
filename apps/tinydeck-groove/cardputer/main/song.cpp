// The song, and every change to it. All changes happen on the UI task (keys and the CYD's taps are
// queued there), and each one is mirrored to the CYD as it happens.
#include "song.h"
#include "gen.h"
#include "wire.h"
#include "engine.h"
#include "quest.h"
#include "esp_random.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <dirent.h>

static const char *TAG = "song";

namespace song {

gv_song_t S;
static bool s_dirty;
static gv_step_t s_clip[GV_TRACKS][GV_STEPS];
static bool s_clip_ok;

struct Style {
    uint8_t bpm, swing, scale;
    uint8_t prm[GV_TRACKS][GV_PARAMS];   // TUNE/WAVE ... DELAY, LEVEL
};

// Sound design per style: drums TUNE DECAY TONE PUNCH DRIVE VARI DELAY LEVEL,
// synths WAVE(0 saw,40 square,70 tri,100 pulse) CUTOFF RESO ENV DECAY GLIDE/ATTACK DELAY LEVEL
static const Style STYLES[STYLE_COUNT] = {
    {84, 34, SC_DORIAN, {   // Lo-fi: dusty, swung, soft keys
        {40, 60, 30, 40, 10, 0, 0, 108}, {50, 55, 70, 50, 5, 0, 22, 88}, {60, 60, 60, 60, 0, 0, 40, 64},
        {50, 30, 20, 40, 0, 0, 0, 66}, {50, 40, 50, 0, 0, 40, 30, 70}, {70, 50, 20, 30, 70, 30, 0, 100},
        {40, 55, 30, 40, 60, 40, 60, 72}, {70, 62, 10, 40, 92, 12, 42, 82}}},
    {124, 8, SC_MINOR, {    // House: four on the floor, stabs, pumping
        {50, 50, 50, 70, 20, 0, 0, 116}, {55, 45, 70, 50, 5, 0, 10, 60}, {62, 52, 64, 70, 10, 0, 30, 100},
        {92, 25, 82, 60, 0, 0, 0, 86}, {50, 40, 60, 0, 0, 70, 20, 58}, {10, 40, 62, 72, 40, 20, 0, 100},
        {10, 72, 40, 50, 50, 20, 50, 68}, {10, 70, 30, 40, 35, 0, 52, 86}}},
    {140, 0, SC_HARM_MIN, { // Trap: long 808s, hat rolls, dark bells
        {30, 118, 20, 60, 30, 0, 0, 110}, {72, 50, 92, 60, 10, 0, 12, 96}, {64, 48, 70, 80, 5, 0, 20, 90},
        {100, 14, 90, 60, 0, 0, 0, 80}, {50, 40, 50, 0, 0, 110, 30, 50}, {70, 40, 0, 10, 105, 62, 0, 104},
        {100, 82, 20, 30, 82, 30, 72, 64}, {70, 50, 10, 80, 120, 72, 60, 70}}},
    {100, 0, SC_MINOR, {    // Synthwave: big snare, driving bass, pads
        {45, 55, 40, 50, 15, 0, 0, 112}, {50, 80, 80, 50, 10, 0, 70, 100}, {60, 60, 60, 60, 0, 0, 60, 70},
        {80, 25, 50, 60, 0, 0, 0, 70}, {50, 50, 50, 0, 0, 10, 40, 74}, {10, 46, 42, 42, 46, 20, 0, 100},
        {10, 76, 32, 30, 90, 40, 80, 70}, {10, 56, 20, 40, 120, 62, 62, 80}}},
    {150, 0, SC_MAJOR, {    // Chip: squares, blips, crunchy
        {60, 30, 80, 90, 30, 0, 0, 100}, {50, 40, 110, 40, 10, 0, 0, 90}, {60, 40, 60, 40, 0, 0, 0, 60},
        {110, 10, 0, 40, 0, 0, 0, 70}, {50, 40, 60, 0, 0, 110, 0, 70}, {40, 110, 0, 0, 60, 10, 0, 90},
        {100, 120, 0, 0, 70, 20, 30, 74}, {40, 110, 0, 0, 30, 0, 20, 60}}},
};

static void defaults_global()
{
    memset(&S.g, 0, sizeof S.g);
    S.g.bpm = 120;
    S.g.volume = 80;
    S.g.octave[0] = S.g.octave[1] = S.g.octave[2] = 4;
}

void apply_style(int style, bool sounds_only)
{
    const Style &st = STYLES[style % STYLE_COUNT];
    S.g.style = (uint8_t)(style % STYLE_COUNT);
    memcpy(S.prm, st.prm, sizeof S.prm);
    if (!sounds_only) {
        S.g.bpm = st.bpm;
        S.g.swing = st.swing;
        S.g.scale = st.scale;
    }
    s_dirty = true;
    wire::send_global();
    wire::send_params();
}

void new_song(int style)
{
    bool playing = S.g.playing;
    uint8_t vol = S.g.volume ? S.g.volume : 80, rot = S.g.cyd_rot;
    memset(&S, 0, sizeof S);
    defaults_global();
    S.g.volume = vol;
    S.g.cyd_rot = rot;
    S.g.playing = playing;
    static const uint8_t keys[] = {0, 2, 4, 5, 7, 9, 10};   // friendly keys
    S.g.key = keys[esp_random() % sizeof keys];
    apply_style(style, false);
    // Pattern A, and B as a variation of it (new hats, percussion and melody): a song to build on.
    gen::pattern(0);
    memcpy(S.pat[1], S.pat[0], sizeof S.pat[0]);
    gen::track(1, TR_HAT);
    gen::track(1, TR_PERC);
    gen::track(1, TR_LEAD);
    S.g.pattern = S.g.next = 0;
    s_dirty = true;
    wire::send_all();
}

void init()
{
    defaults_global();
    if (!load("autosave")) new_song(STYLE_LOFI);
    S.g.playing = 0;
    S.g.rec = 0;
    S.g.fx_down = 0;
}

// ---- edits ----
void set_step(int t, int s, gv_step_t st)
{
    int p = S.g.pattern;
    S.pat[p][t][s] = st;
    s_dirty = true;
    wire::send_step(p, t, s);
    quest::on_event(quest::EV_EDIT, 0);
}

void toggle(int t, int s, int note)
{
    gv_step_t st = S.pat[S.g.pattern][t][s];
    if (st.f & ST_ON) {
        if (gv_is_melodic(t) && note >= 0 && st.n != note) st.n = (uint8_t)note;   // a different note: move it
        else st.f &= ~ST_ON;
    } else {
        st.f = ST_ON;
        st.n = note >= 0 ? (uint8_t)note : gen::note_for(t, S.g.pattern, s);
    }
    set_step(t, s, st);
}

void cycle_step(int t, int s)
{
    // on -> accent -> roll x2 -> roll x3 -> roll x4 -> plain
    gv_step_t st = S.pat[S.g.pattern][t][s];
    if (!(st.f & ST_ON)) { toggle(t, s, -1); return; }
    int r = gv_ratchet(st.f);
    if (!(st.f & ST_ACCENT) && r == 1) st.f |= ST_ACCENT;
    else if (r < 4) st.f = (uint8_t)((st.f & ~ST_RATCHET) | (r << 2));
    else st.f &= ~(ST_ACCENT | ST_RATCHET);
    set_step(t, s, st);
}

void set_param(int t, int p, int v)
{
    v = v < 0 ? 0 : v > 127 ? 127 : v;
    S.prm[t][p] = (uint8_t)v;
    s_dirty = true;
    wire::send_param(t, p);
}

void changed_global()
{
    s_dirty = true;
    wire::send_global();
}

void select(int t)
{
    S.g.sel = (uint8_t)(t & 7);
    changed_global();
}

void mute(int t)
{
    S.g.mute ^= 1 << t;
    changed_global();
}

void solo(int t)
{
    S.g.solo = (S.g.solo == (1 << t)) ? 0 : (uint8_t)(1 << t);
    changed_global();
}

void queue_pattern(int p)
{
    p &= 7;
    if (!S.g.playing) { S.g.pattern = (uint8_t)p; wire::send_pattern(p); }
    S.g.next = (uint8_t)p;
    changed_global();
}

void transport(int cmd)
{
    if (cmd == 0) {
        S.g.playing = !S.g.playing;
        if (S.g.playing) engine::rewind();
    } else if (cmd == 1) S.g.rec = !S.g.rec;
    else if (cmd == 2) S.g.playing = 0;
    changed_global();
}

void dice(int t)
{
    quest::on_event(quest::EV_DICE, 0);
    if (t == 0xFF) {
        gen::pattern(S.g.pattern);
        wire::send_pattern(S.g.pattern);
    } else {
        gen::track(S.g.pattern, t);
        wire::send_pattern(S.g.pattern);
    }
    s_dirty = true;
}

void clear(int t)
{
    int p = S.g.pattern;
    if (t == 0xFF) memset(S.pat[p], 0, sizeof S.pat[p]);
    else memset(S.pat[p][t], 0, sizeof S.pat[p][t]);
    s_dirty = true;
    wire::send_pattern(p);
}

void copy() { memcpy(s_clip, S.pat[S.g.pattern], sizeof s_clip); s_clip_ok = true; }

bool paste()
{
    if (!s_clip_ok) return false;
    memcpy(S.pat[S.g.pattern], s_clip, sizeof s_clip);
    s_dirty = true;
    wire::send_pattern(S.g.pattern);
    return true;
}

// Live notes: played now, and written into the nearer step while recording.
void live_note(int t, int note, bool accent)
{
    engine::play_live(t, note, accent ? 127 : 90);
    quest::on_event(quest::EV_NOTE, note);
    if (!S.g.rec || !S.g.playing) return;
    int s = engine::current_step();
    if (s < 0) return;
    if (engine::step_phase() > 0.5f) s = (s + 1) % GV_STEPS;
    gv_step_t st = {(uint8_t)(ST_ON | (accent ? ST_ACCENT : 0)), (uint8_t)note};
    set_step(t, s, st);
    quest::on_event(quest::EV_REC, note);
}

// ---- files ----
static const uint32_t MAGIC = 0x31474454;   // "TDG1"

static void path(const char *name, char *out, size_t n)
{
    if (!strcmp(name, "autosave")) snprintf(out, n, "/sd/tinydeck/autosave.tdg");
    else snprintf(out, n, "/sd/tinydeck/songs/%s.tdg", name);
}

bool save(const char *name)
{
    mkdir("/sd/tinydeck", 0777);
    mkdir("/sd/tinydeck/songs", 0777);
    char p[96], t[100];
    path(name, p, sizeof p);
    snprintf(t, sizeof t, "%s~", p);
    FILE *f = fopen(t, "wb");
    if (!f) return false;
    uint32_t hdr[2] = {MAGIC, sizeof S};
    gv_song_t copy = S;
    copy.g.playing = 0;
    copy.g.rec = 0;
    copy.g.fx_down = 0;
    bool ok = fwrite(hdr, 1, 8, f) == 8 && fwrite(&copy, 1, sizeof copy, f) == sizeof copy;
    ok = fclose(f) == 0 && ok;
    if (ok) { remove(p); ok = rename(t, p) == 0; }
    if (ok && strcmp(name, "autosave")) { ESP_LOGI(TAG, "saved %s", p); quest::on_event(quest::EV_SAVE, 0); }
    if (ok) s_dirty = false;
    return ok;
}

bool load(const char *name)
{
    char p[96];
    path(name, p, sizeof p);
    FILE *f = fopen(p, "rb");
    if (!f) return false;
    uint32_t hdr[2];
    gv_song_t tmp;
    bool ok = fread(hdr, 1, 8, f) == 8 && hdr[0] == MAGIC && hdr[1] == sizeof tmp && fread(&tmp, 1, sizeof tmp, f) == sizeof tmp;
    fclose(f);
    if (!ok) return false;
    uint8_t playing = S.g.playing;
    S = tmp;
    S.g.playing = playing;
    S.g.next = S.g.pattern;
    if (S.g.bpm < 60 || S.g.bpm > 200) S.g.bpm = 120;
    wire::send_all();
    return true;
}

int list(char names[][24], int max)
{
    DIR *d = opendir("/sd/tinydeck/songs");
    if (!d) return 0;
    int n = 0;
    struct dirent *e;
    while ((e = readdir(d)) != nullptr && n < max) {
        const char *x = strrchr(e->d_name, '.');
        if (!x || strcmp(x, ".tdg")) continue;
        snprintf(names[n], 24, "%.*s", (int)(x - e->d_name), e->d_name);
        n++;
    }
    closedir(d);
    return n;
}

bool next_name(char *out, size_t n)
{
    for (int i = 1; i < 1000; i++) {
        char p[96];
        snprintf(out, n, "beat%03d", i);
        path(out, p, sizeof p);
        struct stat st;
        if (stat(p, &st) != 0) return true;
    }
    return false;
}

bool dirty() { return s_dirty; }

}  // namespace song
