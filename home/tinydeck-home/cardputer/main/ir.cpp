// The IR remote: the Cardputer's IR LED (GPIO44, RMT with a carrier) sends the common TV codes.
// The CYD shows a touch remote; the keys work too.
#include "app.h"
#include "view_home.h"
#include "ir_proto.h"
#include "driver/rmt_tx.h"
#include "driver/rmt_encoder.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include <string.h>
#include <stdlib.h>

namespace {
// ---- the transmitter
rmt_channel_handle_t s_chan;
rmt_encoder_handle_t s_enc;
uint16_t s_carrier;

bool ir_init()
{
    if (s_chan) return true;
    rmt_tx_channel_config_t c = {};
    c.gpio_num = (gpio_num_t)44;
    c.clk_src = RMT_CLK_SRC_DEFAULT;
    c.resolution_hz = 1000000;
    c.mem_block_symbols = 64;
    c.trans_queue_depth = 4;
    if (rmt_new_tx_channel(&c, &s_chan) != ESP_OK) { s_chan = nullptr; return false; }
    rmt_copy_encoder_config_t cc = {};
    if (rmt_new_copy_encoder(&cc, &s_enc) != ESP_OK) { rmt_del_channel(s_chan); s_chan = nullptr; return false; }
    return true;
}

void ir_close()
{
    if (!s_chan) return;
    rmt_del_encoder(s_enc);
    rmt_del_channel(s_chan);
    s_chan = nullptr;
    s_carrier = 0;
}

bool ir_send(nir_proto_t proto, uint32_t addr, uint32_t cmd)
{
    if (!ir_init()) return false;
    static uint16_t dur[NIR_MAX_DURATIONS];
    uint16_t hz0 = 38000;
    int n = nir_encode(proto, addr, cmd, dur, NIR_MAX_DURATIONS, &hz0);
    if (n <= 0) return false;
    uint16_t hz = nir_proto_carrier(proto);
    if (hz != s_carrier) {
        rmt_carrier_config_t cc = {};
        cc.frequency_hz = hz;
        cc.duty_cycle = 0.33f;
        rmt_apply_carrier(s_chan, &cc);
        s_carrier = hz;
    }
    int nsym = (n + 1) / 2;
    rmt_symbol_word_t *sym = (rmt_symbol_word_t *)calloc(nsym, sizeof *sym);
    if (!sym) return false;
    for (int i = 0; i < nsym; i++) {
        sym[i].level0 = 1;
        sym[i].duration0 = dur[2 * i] > 32767 ? 32767 : dur[2 * i];
        sym[i].level1 = 0;
        sym[i].duration1 = 2 * i + 1 < n ? (dur[2 * i + 1] > 32767 ? 32767 : dur[2 * i + 1]) : 100;
    }
    rmt_enable(s_chan);
    rmt_transmit_config_t tx = {};
    int reps = nir_proto_default_repeats(proto);
    bool ok = true;
    for (int r = 0; r <= reps && ok; r++) {
        ok = rmt_transmit(s_chan, s_enc, sym, nsym * sizeof *sym, &tx) == ESP_OK && rmt_tx_wait_all_done(s_chan, 200) == ESP_OK;
        vTaskDelay(pdMS_TO_TICKS(40));
    }
    rmt_disable(s_chan);
    free(sym);
    return ok;
}

// ---- the codes
enum Btn { B_POWER, B_VOLUP, B_VOLDN, B_MUTE, B_CHUP, B_CHDN, B_INPUT, B_UP, B_DOWN, B_LEFT, B_RIGHT, B_OK, B_BACK, B_HOME, B_MENU,
           B_1, B_2, B_3, B_4, B_5, B_6, B_7, B_8, B_9, B_0, B_COUNT };
const char *const BTN_NAMES[B_COUNT] = {"Power", "Vol +", "Vol -", "Mute", "Ch +", "Ch -", "Input", "Up", "Down", "Left", "Right", "OK", "Back", "Home", "Menu",
                                        "1", "2", "3", "4", "5", "6", "7", "8", "9", "0"};
constexpr uint8_t NA = 0xFF;
struct Brand { const char *name; nir_proto_t proto; uint32_t addr; uint8_t cmd[B_COUNT]; };
const Brand BRANDS[] = {
    {"Samsung", NIR_PROTO_SAMSUNG, 0x07, {0x02, 0x07, 0x0B, 0x0F, 0x12, 0x10, 0x01, 0x60, 0x61, 0x65, 0x62, 0x68, 0x58, 0x79, 0x1A, 0x04, 0x05, 0x06, 0x08, 0x09, 0x0A, 0x0C, 0x0D, 0x0E, 0x11}},
    {"LG / Vizio", NIR_PROTO_NEC, 0x04, {0x08, 0x02, 0x03, 0x09, 0x00, 0x01, 0x0B, 0x40, 0x41, 0x07, 0x06, 0x44, 0x28, 0x7C, 0x43, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19, 0x10}},
    {"Sony", NIR_PROTO_SONY12, 0x01, {21, 18, 19, 20, 16, 17, 37, 116, 117, 52, 51, 101, 99, 96, NA, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9}},
    {"Panasonic", NIR_PROTO_PANASONIC, 0x0080, {0x3D, 0x20, 0x21, 0x32, 0x34, 0x35, 0x05, 0x4A, 0x4B, 0x4E, 0x4F, 0x49, NA, NA, NA, 0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19}},
    {"Philips", NIR_PROTO_RC5, 0x00, {12, 16, 17, 13, 32, 33, NA, NA, NA, NA, NA, NA, NA, NA, NA, 1, 2, 3, 4, 5, 6, 7, 8, 9, 0}},
    {"Toshiba", NIR_PROTO_NEC, 0x40, {0x12, 0x1A, 0x1E, 0x10, 0x1B, 0x1F, 0x0F, NA, NA, NA, NA, NA, NA, NA, NA, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09, 0x00}},
};
constexpr int NBRANDS = sizeof BRANDS / sizeof BRANDS[0];

class IrPage : public Page {
public:
    uint8_t page_id() override { return P_IR; }
    int icon() override { return I_IR; }
    uint16_t accent() override { return APPS[A_IR].accent; }
    void leave() override { ir_close(); }
    void key(const kbd::Event &e) override
    {
        if (e.nav == kbd::N_BACK) { nav::pop(); return; }
        if (e.key == kbd::K_TAB) { brand_ = (brand_ + 1) % (NBRANDS + 1); sent_ = -1; sync(true); return; }
        int b = -1;
        switch (e.key) {
            case kbd::K_P: b = B_POWER; break;
            case kbd::K_EQUAL: b = B_VOLUP; break;
            case kbd::K_MINUS: b = B_VOLDN; break;
            case kbd::K_M: b = B_MUTE; break;
            case kbd::K_RBRACKET: b = B_CHUP; break;
            case kbd::K_LBRACKET: b = B_CHDN; break;
            case kbd::K_I: b = B_INPUT; break;
            case kbd::K_SEMI: b = B_UP; break;
            case kbd::K_DOT: b = B_DOWN; break;
            case kbd::K_COMMA: b = B_LEFT; break;
            case kbd::K_SLASH: b = B_RIGHT; break;
            case kbd::K_ENTER: b = B_OK; break;
            case kbd::K_BS: b = B_BACK; break;
            case kbd::K_H: b = B_HOME; break;
            case kbd::K_U: b = B_MENU; break;
            default:
                if (e.key >= kbd::K_1 && e.key <= kbd::K_0) b = B_1 + (e.key - kbd::K_1);
        }
        if (b >= 0) press(b);
    }
    void touch(uint8_t action, uint8_t index) override
    {
        if (action == TA_BACK) { nav::pop(); return; }
        if (action == TA_LEFT || action == TA_RIGHT) { brand_ = (brand_ + (action == TA_LEFT ? NBRANDS : 1)) % (NBRANDS + 1); sync(true); return; }
        if (action == TA_BUTTON && index < B_COUNT) press(index);
    }
    void tick(float dt) override { if (flash_ > 0) flash_ -= dt; }
    bool animating() override { return flash_ > 0; }
    void draw(Gfx &g) override
    {
        uint16_t acc = accent();
        g.fill(0, 0, 240, 135, th::BG);
        cp_status_bar(g, g_st, nullptr, acc);
        draw_icon(g, I_IR, 15, 25, 13, acc, th::BG);
        g.text(26, 25, "IR Remote", th::f_body(), th::TEXT, lgfx::middle_left);
        // the brand, with arrows
        g.sround(8, 38, 224, 30, 10, th::CARD);
        g.text(20, 53, "<", th::f_title(), th::DIM, lgfx::middle_center);
        g.text(220, 53, ">", th::f_title(), th::DIM, lgfx::middle_center);
        g.text(120, 53, brand_ < NBRANDS ? BRANDS[brand_].name : "All TVs (power)", th::f_title(), th::TEXT, lgfx::middle_center);
        // what was just sent
        if (sent_ >= 0) {
            float a = flash_ > 0 ? flash_ / 0.6f : 0;
            uint16_t c = th::mix(th::CARD2, ok_ ? acc : th::BAD, a);
            g.sround(70, 74, 100, 20, 10, c);
            g.text(120, 84, BTN_NAMES[sent_], th::f_body(), th::TEXT, lgfx::middle_center);
        }
        int x = 6;
        x += key_hint(g, x, 100, "Tab", "brand", acc);
        x += key_hint(g, x, 100, "P", "power", acc);
        key_hint(g, x, 100, "= -", "volume", acc);
        x = 6;
        x += key_hint(g, x, 117, "[ ]", "channel", acc);
        x += key_hint(g, x, 117, "M", "mute", acc);
        key_hint(g, x, 117, "I", "input", acc);
    }
    void sync(bool all) override
    {
        uint8_t b[24];
        b[0] = (uint8_t)brand_;
        b[1] = (uint8_t)(sent_ < 0 ? 0xFF : sent_);
        b[2] = ok_;
        const char *nm = brand_ < NBRANDS ? BRANDS[brand_].name : "All TVs (power)";
        int n = (int)strlen(nm);
        memcpy(b + 3, nm, n);
        if (all || dirty_) { lnk::send(L_IRKEY, b, 3 + n); dirty_ = false; }
    }

private:
    void press(int b)
    {
        bool ok = false;
        if (brand_ == NBRANDS) {
            // every brand's power code, one after another
            if (b != B_POWER) { toast(0, "Only Power for all TVs"); return; }
            for (int i = 0; i < NBRANDS; i++) ok |= ir_send(BRANDS[i].proto, BRANDS[i].addr, BRANDS[i].cmd[B_POWER]);
        } else {
            const Brand &br = BRANDS[brand_];
            if (br.cmd[b] == NA) { toast(0, "This brand has no such button"); return; }
            ok = ir_send(br.proto, br.addr, br.cmd[b]);
        }
        sent_ = b;
        ok_ = ok;
        flash_ = 0.6f;
        dirty_ = true;
        if (!ok) toast(2, "IR transmitter not available");
    }
    int brand_ = 0, sent_ = -1;
    bool ok_ = true, dirty_ = true;
    float flash_ = 0;
};
}  // namespace

Page *make_ir() { return new IrPage(); }
