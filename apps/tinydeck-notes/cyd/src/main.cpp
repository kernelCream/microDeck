// TinyDeck Notes, the CYD: the note that is open (or picked in the list) in big type, for the desk.
// The Cardputer sends the text whenever it changes and a small state beside it; this side lays it
// out, follows the cursor while you type, and draws only the bands that changed. Drag to scroll, tap
// a checkbox to tick it, swipe sideways (in the list) for the next or previous note.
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
static float s_scroll, s_scroll_to;
static bool s_dragging;
static float s_hints;
static bool s_dirty = true;

// the text arriving in pieces
static char s_in[NOTE_MAX + 1];
static int s_in_len = -1, s_in_got;
static uint16_t s_in_rev;

static void send(uint8_t type, const void *p, int n)
{
    uint8_t buf[32];
    if (n > 24) return;
    Serial.write(buf, nl_frame(buf, type, p, n));
}

static void relayout()
{
    s_nl = ntext::layout(s_text, s_n, cyd::style(), s_lines, sizeof s_lines / sizeof s_lines[0], &s_h, &s_title_end);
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

static void on_frame(uint8_t type, const uint8_t *p, int len)
{
    s_heard = millis();
    if (type == NL_STATE && len >= (int)sizeof(NState)) {
        NState n;
        memcpy(&n, p, sizeof n);
        bool other = n.index != s_st.index || n.mode != s_st.mode;
        if (memcmp(&n, &s_st, sizeof n)) s_dirty = true;
        s_st = n;
        if (!s_have_state || (other && n.mode == NM_LIST)) { s_scroll = s_scroll_to = 0; }
        s_have_state = true;
        tft.setBrightness(n.bright ? n.bright : 160);
        // the text for this state may still be on its way: ask again only if it doesn't come
        static uint32_t behind_since;
        if (n.rev != s_rev && s_in_len < 0) {
            if (!behind_since) behind_since = millis() | 1;
            else if (millis() - behind_since > 600 && millis() - s_req_at > 400) { s_req_at = millis(); behind_since = 0; send(NL_REQ, nullptr, 0); }
        } else behind_since = 0;
        follow_cursor();
        clamp_scroll();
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
            bool other = s_in_rev != s_rev && s_st.mode == NM_LIST;
            memcpy(s_text, s_in, s_in_len);
            s_n = s_in_len;
            s_text[s_n] = 0;
            s_rev = s_in_rev;
            s_in_len = -1;
            relayout();
            if (other && s_st.mode == NM_LIST) {}   // a new note in the list keeps its place (index change resets it)
            follow_cursor();
            clamp_scroll();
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
        if (nl_feed(&ps, c, &type, &p, &len)) on_frame(type, p, len);
    }
}

// ---------------------------------------------------------------- touch
static void on_tap(int x, int y)
{
    send(NL_TOUCHED, nullptr, 0);
    if (s_st.mode != NM_LIST && s_st.mode != NM_EDIT) return;
    // a checkbox (or the start of its line): tick it
    int cy = y - cyd::TOP + (int)s_scroll;
    for (int i = 0; i < s_nl; i++) {
        const ntext::VLine &l = s_lines[i];
        if (l.kind != ntext::K_TODO && l.kind != ntext::K_DONE) continue;
        int h = nfont::height(l.font) + 6;
        if (cy >= l.y - 3 && cy < l.y + h - 3 && x < cyd::MX + 60) {
            uint8_t m[4] = {(uint8_t)s_rev, (uint8_t)(s_rev >> 8), (uint8_t)l.para, (uint8_t)(l.para >> 8)};
            send(NL_TOGGLE, m, 4);
            return;
        }
    }
}

static void poll_touch()
{
    static bool down;
    static int sx, sy, lx, ly;
    static uint32_t t0;
    static bool moved;
    int x, y;
    bool d = touchXY(&x, &y);
    if (d && !down) { sx = lx = x; sy = ly = y; t0 = millis(); moved = false; }
    if (d && down) {
        if (abs(y - sy) > 8 || abs(x - sx) > 8) moved = true;
        if (moved && abs(y - sy) >= abs(x - sx)) {   // drag: scroll
            s_dragging = true;
            s_scroll_to -= (float)(y - ly);
            clamp_scroll();
            s_scroll = s_scroll_to;
            s_dirty = true;
        }
        lx = x; ly = y;
    }
    if (!d && down) {
        int dx = lx - sx, dy = ly - sy;
        if (!moved && millis() - t0 < 600) on_tap(sx, sy);
        else if (abs(dx) > 70 && abs(dx) > 2 * abs(dy) && s_st.mode == NM_LIST) {
            int8_t dir = dx < 0 ? 1 : -1;
            send(NL_SWIPE, &dir, 1);
        } else if (moved) send(NL_TOUCHED, nullptr, 0);
        s_dragging = false;
    }
    down = d;
}

// ---------------------------------------------------------------- the loop
void setup()
{
    setCpuFrequencyMhz(240);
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
    pickDisplaySpeed();
    screen.begin(&tft);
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
    // easing
    if (!s_dragging && fabsf(s_scroll - s_scroll_to) > 0.3f) { s_scroll = th::approach(s_scroll, s_scroll_to, 14, dt); s_dirty = true; }
    else if (!s_dragging && s_scroll != s_scroll_to) { s_scroll = s_scroll_to; s_dirty = true; }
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
    bool moving = fabsf(s_scroll - s_scroll_to) > 0.3f || (s_hints > 0.01f && s_hints < 0.99f) || s_dragging;
    delay(moving ? 2 : 8);
}
