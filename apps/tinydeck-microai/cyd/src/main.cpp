// MicroAI, the CYD: the conversation, formatted. The Cardputer sends each message as it grows (an answer
// streams in a few words at a time); this side keeps a copy, lays it out again from the message that
// changed, follows the end while the answer comes, and draws only the bands that changed.
// Touch: drag to scroll (it glides on when let go); New, Again (the last question again) and Stop in the
// header; the round button, or a tap on the header, goes back to the end.
// -DCYD_S3: the link on IO43/44 either way round at 5 Mbaud, each frame drawn whole and sent turned, in step
// with the panel's refresh (no tearing while the answer scrolls).
#include "tdk_return_cyd.h"
#include "lgfx_cyd.h"
#include "ai_view.h"

using namespace aview;

static Screen screen(320, 240, 24);

// ---------------------------------------------------------------- the conversation
static char s_buf[AI_TEXT_MAX + 1024];
static int s_used;
static int s_off[AI_MSGS_MAX], s_len[AI_MSGS_MAX];
static uint8_t s_role[AI_MSGS_MAX];
static int s_nm;
static uint16_t s_rev = 0xFFFF;
static AState s_st;
static bool s_have_state;
static uint32_t s_heard, s_req_at;
static int s_changed_from = 0;   // the first message to lay out again (s_nm + 1: nothing)

static amd::Line s_lines[1500];
static amd::Layout s_lay;
static amd::Msg s_m[AI_MSGS_MAX];

static float s_scroll, s_scroll_to;
static bool s_follow = true, s_dragging, s_dirty = true;
static float s_vel, s_fling;     // a drag's speed and the glide after it (px/s)
static int s_pressed = -1;       // the button under a finger

static void send(uint8_t type, const void *p, int n)
{
    uint8_t buf[32];
    if (n > 24) return;
    Serial.write(buf, al_frame(buf, type, p, n));
}

static void ask_again()
{
    if (millis() - s_req_at > 300) { s_req_at = millis(); send(AL_REQ, nullptr, 0); }
}

static void changed(int from)
{
    if (from < s_changed_from) s_changed_from = from;
    s_dirty = true;
}

// n more bytes of message i, at offset off (what it has must end there)
static bool append(int i, int off, const uint8_t *p, int n)
{
    if (i < 0 || i >= s_nm || off != s_len[i]) return false;
    if (s_used + n > (int)sizeof s_buf) return false;
    int at = s_off[i] + s_len[i];
    if (at < s_used) memmove(s_buf + at + n, s_buf + at, s_used - at);   // a message before the last: the rest moves along
    memcpy(s_buf + at, p, n);
    s_used += n;
    s_len[i] += n;
    for (int k = i + 1; k < s_nm; k++) s_off[k] += n;
    changed(i);
    return true;
}

static cyd::View view();
// the Cardputer's scroll keys
static void scroll_cmd(int16_t v)
{
    float ms = (float)cyd::max_scroll(view());
    if (v == AL_SCROLL_END) { s_follow = true; s_scroll_to = ms; }
    else if (v == AL_SCROLL_TOP) { s_follow = false; s_scroll_to = 0; }
    else {
        s_scroll_to += v;
        if (s_scroll_to < 0) s_scroll_to = 0;
        if (s_scroll_to > ms) s_scroll_to = ms;
        s_follow = s_scroll_to >= ms - 2;
    }
    s_dirty = true;
}

static void on_frame(uint8_t type, const uint8_t *p, int len)
{
    s_heard = millis();
    if (type == AL_STATE && len >= (int)sizeof(AState)) {
        AState n;
        memcpy(&n, p, sizeof n);
        if (memcmp(&n, &s_st, sizeof n)) s_dirty = true;
        if (strcmp(n.model, s_st.model)) changed(0);   // the label on the answers
        s_st = n;
        s_have_state = true;
        tft.setBrightness(n.bright ? n.bright : 170);
        // the conversation it describes isn't the one here: ask for it
        if (n.rev != s_rev || n.nmsg != s_nm) {
            static uint32_t behind_since;
            if (!behind_since) behind_since = millis() | 1;
            else if (millis() - behind_since > 700) { behind_since = 0; ask_again(); }
        }
        return;
    }
    if (len < 2) return;
    if (type == AL_SCROLL) { scroll_cmd((int16_t)(p[0] | p[1] << 8)); return; }
    uint16_t rev = (uint16_t)(p[0] | p[1] << 8);
    if (type == AL_RESET) {
        s_rev = rev;
        s_nm = 0;
        s_used = 0;
        s_scroll = s_scroll_to = 0;
        s_follow = true;
        changed(0);
        return;
    }
    if (rev != s_rev) { ask_again(); return; }
    if (type == AL_MSG && len >= 4) {
        int i = p[2];
        if (i != s_nm || s_nm >= AI_MSGS_MAX) { ask_again(); return; }
        s_off[i] = s_used, s_len[i] = 0, s_role[i] = p[3];
        s_nm++;
        changed(i);
    } else if (type == AL_APPEND && len >= 5) {
        if (!append(p[2], p[3] | p[4] << 8, p + 5, len - 5)) ask_again();
    }
}

static void poll_link()
{
    static al_parser_t ps;
    while (Serial.available()) {
        uint8_t c = (uint8_t)Serial.read(), type;
        tdk_home_feed(c);
        const uint8_t *p;
        int len;
        if (al_feed(&ps, c, &type, &p, &len)) {
#ifdef CYD_S3
            s3link.heard();
#endif
            on_frame(type, p, len);
        }
    }
}

static cyd::View view()
{
    cyd::View v;
    v.m = s_m;
    v.nm = s_nm;
    v.lay = &s_lay;
    v.scroll = s_scroll;
    v.st = s_st;
    v.linked = s_have_state && millis() - s_heard < 3000;
    v.t = millis() / 1000.0f;
    v.follow = s_follow;
    v.pressed = s_pressed;
    return v;
}

static void relayout()
{
    if (s_changed_from > s_nm) return;
    for (int i = 0; i < s_nm; i++) s_m[i] = {s_buf + s_off[i], s_len[i], s_role[i]};
    s_lay.build(s_m, s_nm, cyd::style(), s_changed_from > 0 ? s_changed_from : 0);
    s_changed_from = s_nm + 1;
    float ms = (float)cyd::max_scroll(view());
    if (s_follow) s_scroll_to = ms;
    if (s_scroll_to > ms) s_scroll_to = ms;
}

// ---------------------------------------------------------------- touch
static void to_end()
{
    s_follow = true;
    s_fling = 0;
    s_scroll_to = (float)cyd::max_scroll(view());
    s_dirty = true;
}

static void poll_touch()
{
    static bool down, moved;
    static int sx, sy, ly, btn;
    static uint32_t t0, lt;
    int x, y;
    bool d = touchXY(&x, &y);
    uint32_t now = millis();
    if (d && !down) {
        sx = x; sy = ly = y; t0 = lt = now; moved = false;
        s_vel = s_fling = 0;
        btn = cyd::hit(view(), x, y);
        s_pressed = btn;   // lit at once
        s_dirty = true;
    }
    if (d && down) {
        if (!moved && (abs(y - sy) > 8 || abs(x - sx) > 8)) { moved = true; s_pressed = -1; s_dirty = true; }
        if (moved && btn < 0) {
            s_dragging = true;
            s_scroll_to -= (float)(y - ly);
            float ms = (float)cyd::max_scroll(view());
            if (s_scroll_to < 0) s_scroll_to = 0;
            if (s_scroll_to > ms) s_scroll_to = ms;
            s_follow = s_scroll_to >= ms - 2;
            s_scroll = s_scroll_to;
            if (now > lt) s_vel = 0.6f * s_vel + 0.4f * (-(float)(y - ly) * 1000.0f / (float)(now - lt));
            s_dirty = true;
        }
        ly = y, lt = now;
    }
    if (!d && down) {
        if (!moved && now - t0 < 600) {
            uint8_t a = 0xFF;
            if (btn == cyd::B_NEW) a = AD_NEW;
            else if (btn == cyd::B_AGAIN) a = AD_AGAIN;
            else if (btn == cyd::B_STOP) a = AD_STOP;
            if (a != 0xFF) { send(AL_DO, &a, 1); to_end(); }
            else if (btn == cyd::B_END || sy < cyd::TOP + 6) to_end();   // the button or the header: back to the end
        } else if (s_dragging && now - lt < 80) s_fling = s_vel;   // let go moving: it glides on
        send(AL_TOUCHED, nullptr, 0);
        s_dragging = false;
        s_pressed = -1;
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
    cyds3::begin(tft, 170);                          // the maker's panel set-up, this panel's VCOM, the right way up
    pickDisplaySpeed();
    cyds3::landscape(tft);
    cyds3::measure_refresh(tft);
    screen.begin(&tft, true);   // the whole frame, sent turned and in step with the refresh
    gfx_frame_pusher() = [](LGFX_Device *, const void *px, int w, int h) {
        if (w != 320 || h != 240) return false;
        cyds3::send_turned(tft, (const uint16_t *)px, 0, h);
        return true;
    };
#else
    Serial.setRxBufferSize(16384);
    Serial.begin(AL_BAUD);
    pinMode(T_CLK, OUTPUT); pinMode(T_MOSI, OUTPUT); pinMode(T_CS, OUTPUT); pinMode(T_MISO, INPUT); pinMode(T_IRQ, INPUT);
    digitalWrite(T_CS, HIGH);
    prefs.begin("groove", true);   // the touch calibration TinyDeck stored on this CYD
    calOk = prefs.getBytes("cal", cal, sizeof cal) == sizeof cal;
    prefs.end();
    tft.init();
    tft.setRotation(3);
    tft.setBrightness(170);
    pickDisplaySpeed();
    screen.begin(&tft);
#endif
    s_lay.lines = s_lines;
    s_lay.max = sizeof s_lines / sizeof s_lines[0];
    snprintf(s_st.model, sizeof s_st.model, "MicroAI");
    s_st.phase = AP_READY;
    send(AL_REQ, nullptr, 0);
}

void loop()
{
    static uint32_t last = millis(), last_draw;
    poll_link();
    poll_touch();
    uint32_t now = millis();
    float dt = (now - last) / 1000.0f;
    last = now;
    if (dt > 0.1f) dt = 0.1f;
    if ((!s_have_state || now - s_heard > 1500) && now - s_req_at > 600) { s_req_at = now; send(AL_REQ, nullptr, 0); }
#ifdef CYD_S3
    if (!s_have_state) s3link.try_other(Serial, cyds3::LINK_BAUD);   // nothing heard yet: maybe the wires are the other way round
#endif
    relayout();
    // the glide after a drag
    if (s_fling != 0 && !s_dragging) {
        float ms = (float)cyd::max_scroll(view()), before = s_scroll_to;
        s_scroll_to += s_fling * dt;
        if (s_scroll_to < 0) s_scroll_to = 0;
        if (s_scroll_to > ms) s_scroll_to = ms;
        s_follow = s_scroll_to >= ms - 2;
        s_fling *= expf(-4.0f * dt);
        if (fabsf(s_fling) < 30 || s_scroll_to == before) s_fling = 0;
        s_dirty = true;
    }
    // easing
    if (!s_dragging && fabsf(s_scroll - s_scroll_to) > 0.4f) { s_scroll = th::approach(s_scroll, s_scroll_to, 12, dt); s_dirty = true; }
    else if (!s_dragging && s_scroll != s_scroll_to) { s_scroll = s_scroll_to; s_dirty = true; }
    bool anim = s_st.phase == AP_SENDING || s_st.phase == AP_THINKING;
    if (s_dirty || (anim && now - last_draw > 50) || now - last_draw > 1000) {
        s_dirty = false;
        last_draw = now;
        cyd::View v = view();
        screen.render([&](Gfx &g) { cyd::draw(g, v); }, 0, 240, false);
    }
    bool moving = fabsf(s_scroll - s_scroll_to) > 0.4f || s_dragging || anim || s_fling != 0;
    delay(moving ? 2 : 6);
}
