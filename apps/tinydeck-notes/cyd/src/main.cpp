// TinyDeck Notes, the CYD: the notes to touch. The list of notes (tap one to read it, + for a new one), a
// note in big type for the desk (tap a box to tick it, tap the text to write there; pin, delete and write
// in the bar above), and the note being written (tap to put the cursor there; to do, bullet and heading
// for its line; Done). Drag to scroll (it glides on when let go), swipe right to go back.
// The Cardputer holds the notes and the keyboard: it sends the text whenever it changes, the list, and a
// small state beside them; this side lays them out, follows the cursor while you type, and draws only
// what changed. What a tap asks goes back to it (NL_DO).
// -DCYD_S3, the CYD-S3: capacitive touch, the link on IO43/44 either way round, the whole frame drawn
// and then sent at once (no tearing while scrolling). Without it, the classic CYD: drawn in bands.
#include "tdk_return_cyd.h"
#include "lgfx_cyd.h"
#include "notes_view.h"

using namespace nview;

static Screen screen(320, 240, 24);

// ---------------------------------------------------------------- what we know
static char s_text[NOTE_MAX + 1];
static int s_n;
static uint16_t s_rev = 0xFFFF;              // the text we have
static NState s_st;
static bool s_have_state;
static uint32_t s_heard, s_req_at;
static ntext::VLine s_lines[700];
static int s_nl, s_h, s_title_end;
static float s_scroll, s_scroll_to;          // the note
static float s_lscroll, s_lscroll_to;        // the list
static float s_vel, s_fling;                 // a drag's speed, and the glide after it (px/s)
static bool s_dragging;
static float s_hints;
static bool s_dirty = true;

// the list of notes
static cyd::ListRow s_rows[cyd::MAX_ROWS];
static int s_nrows;
static uint16_t s_lrev = 0xFFFF;

// this screen's own pages: the Cardputer only knows its list, the editor and the question
static bool s_viewing;                       // a note open here (the Cardputer is on its list)
static bool s_back_to_list;                  // leaving the editor from here: to the list, not the note
static int s_open_want = -1;                 // a row tapped: open it once the Cardputer has it on show
static uint32_t s_open_at;
static int s_pressed = cyd::C_NONE, s_pressed_row = -1;   // under a finger

// the text arriving in pieces
static char s_in[NOTE_MAX + 1];
static int s_in_len = -1, s_in_got;
static uint16_t s_in_rev;

// the list arriving a row at a time
static int s_lin_total = -1, s_lin_got;
static uint16_t s_lin_rev;

static void send(uint8_t type, const void *p, int n)
{
    uint8_t buf[32];
    if (n > 24) return;
    Serial.write(buf, nl_frame(buf, type, p, n));
}

static void put16(uint8_t *p, int v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }

static void send_do(uint8_t what, const uint8_t *args = nullptr, int n = 0)
{
    uint8_t m[8] = {what};
    if (n > 7) n = 7;
    if (n) memcpy(m + 1, args, n);
    send(NL_DO, m, 1 + n);
}

static void relayout()
{
    s_nl = ntext::layout(s_text, s_n, cyd::style(), s_lines, sizeof s_lines / sizeof s_lines[0], &s_h, &s_title_end);
}

static uint8_t page()
{
    if (s_st.mode == NM_EDIT) return cyd::P_EDIT;
    if (s_st.mode == NM_CONFIRM) return cyd::P_NOTE;
    return s_viewing ? cyd::P_NOTE : cyd::P_LIST;
}

static cyd::View view()
{
    cyd::View v;
    v.text = s_text;
    v.n = s_n;
    v.lines = s_lines;
    v.nl = s_nl;
    v.content_h = s_h;
    v.title_end = s_title_end;
    v.scroll = s_scroll;
    v.st = s_st;
    v.cursor_on = s_st.mode == NM_EDIT && (millis() % 1060) < 640;
    v.hints = s_hints;
    v.have = s_st.mode == NM_EDIT || s_st.mode == NM_CONFIRM || s_st.count > 0;
    v.linked = s_have_state && millis() - s_heard < 3000;
    v.page = page();
    v.rows = s_rows;
    v.nrows = s_nrows;
    v.lscroll = s_lscroll;
    v.pressed = s_pressed;
    v.pressed_row = s_pressed_row >= 0 ? s_pressed_row : s_open_want - 1;
    return v;
}

// while typing, keep the cursor's line in view (with a line of room around it)
static void follow_cursor()
{
    if (s_st.mode != NM_EDIT || s_dragging) return;
    int li = ntext::line_of(s_lines, s_nl, s_st.cursor);
    int y = s_lines[li].y, h = nfont::height(s_lines[li].font) + 6;
    int view_h = cyd::H - cyd::TOP - 24;
    if (y - 20 < s_scroll_to) s_scroll_to = (float)(y - 20);
    if (y + h + 20 > s_scroll_to + view_h) s_scroll_to = (float)(y + h + 20 - view_h);
}

static void clamp_scroll()
{
    cyd::View v = view();
    float m = (float)cyd::max_scroll(v);
    if (s_scroll_to > m) s_scroll_to = m;
    if (s_scroll_to < 0) s_scroll_to = 0;
}

static void clamp_lscroll()
{
    cyd::View v = view();
    float m = (float)cyd::list_max_scroll(v);
    if (s_lscroll_to > m) s_lscroll_to = m;
    if (s_lscroll_to < 0) s_lscroll_to = 0;
}

// the list's row i in view (the Cardputer's keys moved its pick)
static void reveal_row(int i)
{
    if (i < 0 || i >= s_nrows) return;
    float top = (float)(i * cyd::ROW_H), view_h = (float)(cyd::H - cyd::BAR);
    if (top < s_lscroll_to) s_lscroll_to = top;
    if (top + cyd::ROW_H > s_lscroll_to + view_h) s_lscroll_to = top + cyd::ROW_H - view_h + 8;
    clamp_lscroll();
}

// a row tapped: the note opens here once the Cardputer has it on show (its text here too)
static void check_open()
{
    if (s_open_want < 0) return;
    if (s_st.mode == NM_LIST && s_st.index == s_open_want && s_st.rev == s_rev) {
        s_viewing = true;
        s_scroll = s_scroll_to = 0;
        s_open_want = -1;
        s_dirty = true;
    } else if (millis() - s_open_at > 1500) {   // no answer: let it go
        s_open_want = -1;
        s_dirty = true;
    }
}

static void on_state(const NState &n)
{
    bool other = n.index != s_st.index || n.mode != s_st.mode;
    if (memcmp(&n, &s_st, sizeof n)) s_dirty = true;
    if (s_have_state) {
        if (n.mode == NM_EDIT && s_st.mode != NM_EDIT) s_back_to_list = false;
        if (s_st.mode == NM_EDIT && n.mode == NM_LIST) { s_viewing = !s_back_to_list; s_back_to_list = false; }   // done writing
        if (n.count < s_st.count && n.mode == NM_LIST) s_viewing = false;                                          // a note deleted
        if (n.index != s_st.index && n.mode == NM_LIST && !s_viewing) reveal_row(n.index - 1);   // the Cardputer's keys moved its pick
    }
    if (n.count == 0) s_viewing = false;
    s_st = n;
    if (!s_have_state || (other && n.mode == NM_LIST)) s_scroll = s_scroll_to = 0;
    s_have_state = true;
    tft.setBrightness(n.bright ? n.bright : 160);
    // the text or the list for this state may still be on its way: ask again only if they don't come
    static uint32_t behind_since;
    bool behind = (n.rev != s_rev && s_in_len < 0) || (n.lrev != s_lrev && s_lin_total < 0);
    if (behind) {
        if (!behind_since) behind_since = millis() | 1;
        else if (millis() - behind_since > 600 && millis() - s_req_at > 400) { s_req_at = millis(); behind_since = 0; send(NL_REQ, nullptr, 0); }
    } else behind_since = 0;
    follow_cursor();
    clamp_scroll();
    check_open();
}

static void on_frame(uint8_t type, const uint8_t *p, int len)
{
    s_heard = millis();
    if (type == NL_STATE && len >= (int)sizeof(NState)) {
        NState n;
        memcpy(&n, p, sizeof n);
        on_state(n);
    } else if (type == NL_TEXT_BEGIN && len >= 4) {
        s_in_rev = (uint16_t)(p[0] | p[1] << 8);
        s_in_len = p[2] | p[3] << 8;
        s_in_got = 0;
        if (s_in_len > NOTE_MAX) s_in_len = -1;
        if (s_in_len == 0) {
            s_n = 0;
            s_text[0] = 0;
            s_rev = s_in_rev;
            s_in_len = -1;
            relayout();
            check_open();
            s_dirty = true;
        }
    } else if (type == NL_TEXT_DATA && len >= 4 && s_in_len > 0) {
        uint16_t rev = (uint16_t)(p[0] | p[1] << 8);
        int off = p[2] | p[3] << 8, k = len - 4;
        if (rev != s_in_rev || off != s_in_got || off + k > s_in_len) {   // a piece went missing
            s_in_len = -1;
            if (millis() - s_req_at > 200) { s_req_at = millis(); send(NL_REQ, nullptr, 0); }
            return;
        }
        memcpy(s_in + off, p + 4, k);
        s_in_got += k;
        if (s_in_got == s_in_len) {
            memcpy(s_text, s_in, s_in_len);
            s_n = s_in_len;
            s_text[s_n] = 0;
            s_rev = s_in_rev;
            s_in_len = -1;
            relayout();
            follow_cursor();
            clamp_scroll();
            check_open();
            s_dirty = true;
        }
    } else if (type == NL_LIST_BEGIN && len >= 4) {
        s_lin_rev = (uint16_t)(p[0] | p[1] << 8);
        s_lin_total = p[2] | p[3] << 8;
        s_lin_got = 0;
        if (s_lin_total == 0) {
            s_nrows = 0;
            s_lrev = s_lin_rev;
            s_lin_total = -1;
            clamp_lscroll();
            s_dirty = true;
        }
    } else if (type == NL_LIST_ROW && len >= 10 && s_lin_total > 0) {
        uint16_t rev = (uint16_t)(p[0] | p[1] << 8);
        int i = p[2] | p[3] << 8;
        if (rev != s_lin_rev || i != s_lin_got) {   // a row went missing
            s_lin_total = -1;
            if (millis() - s_req_at > 200) { s_req_at = millis(); send(NL_REQ, nullptr, 0); }
            return;
        }
        if (i < cyd::MAX_ROWS) {
            cyd::ListRow &r = s_rows[i];
            memcpy(&r.mtime, p + 4, 4);
            r.pinned = p[8];
            int k = 9, tn = p[k++];
            if (k + tn > len) tn = len - k;
            int tc = tn < (int)sizeof r.title - 1 ? tn : (int)sizeof r.title - 1;
            memcpy(r.title, p + k, tc);
            r.title[tc] = 0;
            k += tn;
            int sn = k < len ? p[k++] : 0;
            if (k + sn > len) sn = len - k;
            int sc = sn < (int)sizeof r.snip - 1 ? sn : (int)sizeof r.snip - 1;
            memcpy(r.snip, p + k, sc);
            r.snip[sc] = 0;
        }
        if (++s_lin_got == s_lin_total) {
            s_nrows = s_lin_total < cyd::MAX_ROWS ? s_lin_total : cyd::MAX_ROWS;
            s_lrev = s_lin_rev;
            s_lin_total = -1;
            clamp_lscroll();
            if (!s_viewing) reveal_row(s_st.index - 1);
            s_dirty = true;
        }
    }
}

static void poll_link()
{
    static nl_parser_t ps;
    while (Serial.available()) {
        uint8_t c = (uint8_t)Serial.read(), type;
        tdk_home_feed(c);
        const uint8_t *p;
        int len;
        if (nl_feed(&ps, c, &type, &p, &len)) {
#ifdef CYD_S3
            s3link.heard();
#endif
            on_frame(type, p, len);
        }
    }
}

// ---------------------------------------------------------------- touch
// the checkbox under a tap: the offset of its line, -1 none
static int checkbox_at(int x, int y)
{
    if (x >= cyd::MX + 32 || y < cyd::BAR) return -1;
    int cy = y - cyd::TOP + (int)s_scroll;
    for (int i = 0; i < s_nl; i++) {
        const ntext::VLine &l = s_lines[i];
        if (l.kind != ntext::K_TODO && l.kind != ntext::K_DONE) continue;
        int h = nfont::height(l.font) + 6;
        if (cy >= l.y - 3 && cy < l.y + h - 3) return l.para;
    }
    return -1;
}

static void go_back()
{
    uint8_t pg = page();
    if (pg == cyd::P_EDIT) { s_back_to_list = false; send_do(DO_DONE); }   // to the note
    else if (pg == cyd::P_NOTE && s_st.mode == NM_LIST) {
        s_viewing = false;
        reveal_row(s_st.index - 1);
        s_lscroll = s_lscroll_to;
        s_dirty = true;
    }
}

static void on_tap(int x, int y, int ctl, int row)
{
    uint8_t pg = page();
    uint8_t a[6];
    switch (ctl) {
        case cyd::C_NEW: send_do(DO_NEW); return;
        case cyd::C_BACK:
            if (pg == cyd::P_EDIT) { s_back_to_list = true; send_do(DO_DONE); }
            else go_back();
            return;
        case cyd::C_DONE: s_back_to_list = false; send_do(DO_DONE); return;
        case cyd::C_PIN: send_do(DO_PIN); return;
        case cyd::C_DELETE: send_do(DO_DELETE); return;
        case cyd::C_EDIT:
            put16(a, s_st.index), put16(a + 2, s_rev), put16(a + 4, 0xFFFF);
            send_do(DO_EDIT, a, 6);
            return;
        case cyd::C_TODO:
        case cyd::C_BULLET:
        case cyd::C_HEAD: {
            uint8_t k = ctl == cyd::C_TODO ? ntext::K_TODO : ctl == cyd::C_BULLET ? ntext::K_BULLET : ntext::K_HEAD;
            send_do(DO_STYLE, &k, 1);
            return;
        }
        case cyd::C_KEEP:
        case cyd::C_YES: {
            uint8_t yes = ctl == cyd::C_YES;
            if (yes) s_viewing = false;
            send_do(DO_CONFIRM, &yes, 1);
            return;
        }
        default: break;
    }
    if (s_st.mode == NM_CONFIRM) return;
    if (pg == cyd::P_LIST) {   // a note: the Cardputer picks it, and it opens here once it's on show
        if (row < 0) return;
        put16(a, row + 1);
        send_do(DO_OPEN, a, 2);
        s_open_want = row + 1;
        s_open_at = millis();
        check_open();
        return;
    }
    if (y < cyd::BAR) return;
    // the note: a box ticks; anywhere else in the text writes there
    int box = checkbox_at(x, y);
    if (box >= 0) {
        put16(a, s_rev), put16(a + 2, box);
        send(NL_TOGGLE, a, 4);
        return;
    }
    int off = cyd::offset_at(view(), x, y);
    if (pg == cyd::P_EDIT) {
        put16(a, s_rev), put16(a + 2, off);
        send_do(DO_CURSOR, a, 4);
    } else {
        put16(a, s_st.index), put16(a + 2, s_rev), put16(a + 4, off);
        send_do(DO_EDIT, a, 6);
    }
}

static void poll_touch()
{
    static bool down, moved, vertical;
    static int sx, sy, lx, ly, ctl, row;
    static uint32_t t0, lt;
    int x, y;
    bool d = touchXY(&x, &y);
    uint32_t now = millis();
    uint8_t pg = page();
    if (d && !down) {   // a finger down: a control, a row, or the page
        sx = lx = x, sy = ly = y, t0 = lt = now;
        moved = vertical = false;
        s_vel = s_fling = 0;
        cyd::View v = view();
        ctl = cyd::hit(v, x, y);
        row = ctl == cyd::C_NONE ? cyd::row_at(v, x, y) : -1;
        s_pressed = ctl, s_pressed_row = row;   // lit at once, before the Cardputer answers
        s_dirty = true;
    }
    if (d && down) {
        if (!moved && (abs(y - sy) > 8 || abs(x - sx) > 8)) {
            moved = true;
            vertical = abs(y - sy) >= abs(x - sx);
            s_pressed = cyd::C_NONE, s_pressed_row = -1;
            s_dirty = true;
        }
        if (moved && vertical && ctl == cyd::C_NONE && s_st.mode != NM_CONFIRM) {   // drag: scroll
            s_dragging = true;
            float *to = pg == cyd::P_LIST ? &s_lscroll_to : &s_scroll_to;
            *to -= (float)(y - ly);
            if (pg == cyd::P_LIST) clamp_lscroll(), s_lscroll = s_lscroll_to;
            else clamp_scroll(), s_scroll = s_scroll_to;
            if (now > lt) s_vel = 0.6f * s_vel + 0.4f * (-(float)(y - ly) * 1000.0f / (float)(now - lt));
            s_dirty = true;
        }
        lx = x, ly = y, lt = now;
    }
    if (!d && down) {
        int dx = lx - sx, dy = ly - sy;
        if (!moved && now - t0 < 700) on_tap(sx, sy, ctl, row);
        else if (moved && !vertical && dx > 70 && abs(dx) > 2 * abs(dy)) go_back();   // swipe right: back
        else if (s_dragging && now - lt < 80) s_fling = s_vel;                         // let go moving: it glides on
        send(NL_TOUCHED, nullptr, 0);
        s_dragging = false;
        s_pressed = cyd::C_NONE, s_pressed_row = -1;
        s_dirty = true;
    }
    down = d;
}

// ---------------------------------------------------------------- the loop
void setup()
{
    setCpuFrequencyMhz(240);
#ifdef CYD_S3
    s3link.begin(Serial, cyds3::LINK_BAUD, 16384);   // the UART connector, the way round that worked last time
    cyds3::begin(tft, 160);                 // the maker's panel set-up, this panel's VCOM, the right way up
#else
    Serial.setRxBufferSize(16384);
    Serial.begin(NL_BAUD);
    pinMode(T_CLK, OUTPUT); pinMode(T_MOSI, OUTPUT); pinMode(T_CS, OUTPUT); pinMode(T_MISO, INPUT); pinMode(T_IRQ, INPUT);
    digitalWrite(T_CS, HIGH);
    prefs.begin("groove", true);   // the touch calibration TinyDeck stored on this CYD
    calOk = prefs.getBytes("cal", cal, sizeof cal) == sizeof cal;
    prefs.end();
    tft.init();
    tft.setRotation(3);
    tft.setBrightness(160);
#endif
    pickDisplaySpeed();
#ifdef CYD_S3
    screen.begin(&tft, true);   // the whole frame: drawn, then sent in one go
#else
    screen.begin(&tft);
#endif
    relayout();
    send(NL_REQ, nullptr, 0);
}

void loop()
{
    static uint32_t last = millis(), last_draw, last_blink_phase;
    poll_link();
    poll_touch();
    uint32_t now = millis();
    float dt = (now - last) / 1000.0f;
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    // nobody there: ask again
    if ((!s_have_state || now - s_heard > 1500) && now - s_req_at > 500) { s_req_at = now; send(NL_REQ, nullptr, 0); }
#ifdef CYD_S3
    if (!s_have_state) s3link.try_other(Serial, cyds3::LINK_BAUD);   // nothing heard yet: maybe the wires are the other way round
#endif
    check_open();
    // the glide after a drag
    if (s_fling != 0 && !s_dragging) {
        bool list = page() == cyd::P_LIST;
        float *to = list ? &s_lscroll_to : &s_scroll_to, before = *to;
        *to += s_fling * dt;
        if (list) clamp_lscroll();
        else clamp_scroll();
        s_fling *= expf(-4.0f * dt);
        if (fabsf(s_fling) < 30 || *to == before) s_fling = 0;
    }
    // easing
    if (!s_dragging && fabsf(s_scroll - s_scroll_to) > 0.3f) { s_scroll = th::approach(s_scroll, s_scroll_to, 14, dt); s_dirty = true; }
    else if (!s_dragging && s_scroll != s_scroll_to) { s_scroll = s_scroll_to; s_dirty = true; }
    if (!s_dragging && fabsf(s_lscroll - s_lscroll_to) > 0.3f) { s_lscroll = th::approach(s_lscroll, s_lscroll_to, 14, dt); s_dirty = true; }
    else if (!s_dragging && s_lscroll != s_lscroll_to) { s_lscroll = s_lscroll_to; s_dirty = true; }
    float ht = (s_st.flags & NS_ACTIVE) ? 1.0f : 0.0f;
    if (fabsf(s_hints - ht) > 0.01f) { s_hints = th::approach(s_hints, ht, ht > 0 ? 8 : 2.5f, dt); s_dirty = true; }
    else s_hints = ht;
    uint32_t phase = s_st.mode == NM_EDIT ? (now % 1060) < 640 : 0;
    if (phase != last_blink_phase) { last_blink_phase = phase; s_dirty = true; }
    // draw when something changed (and now and then for the clock and the link)
    if (s_dirty || now - last_draw > 1000) {
        s_dirty = false;
        last_draw = now;
        cyd::View v = view();
        screen.render([&](Gfx &g) { cyd::draw(g, v); }, 0, 240, false);
    }
    bool moving = fabsf(s_scroll - s_scroll_to) > 0.3f || fabsf(s_lscroll - s_lscroll_to) > 0.3f || s_fling != 0 ||
                  (s_hints > 0.01f && s_hints < 0.99f) || s_dragging;
    delay(moving ? 2 : 8);
}
