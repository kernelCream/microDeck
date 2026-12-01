// TV remote through the Cardputer's built-in IR LED (GPIO 44).
// Samsung, LG (also many Vizio), Sony and Philips (RC5) TV codes.
#include <driver/rmt.h>
#include <vector>
#include "tool.h"

namespace tools {
using namespace ui;

static const gpio_num_t IR_PIN = GPIO_NUM_44;
static const rmt_channel_t IR_CH = RMT_CHANNEL_3;
static bool irReady = false;

enum Proto : uint8_t { P_NEC, P_SAMSUNG, P_SONY, P_RC5 };
enum Btn { B_POWER, B_VOLUP, B_VOLDN, B_MUTE, B_CHUP, B_CHDN, B_INPUT, B_COUNT };

struct Brand {
    const char* name;
    Proto proto;
    uint8_t addr;
    int16_t btn[B_COUNT];  // command per button, -1 = not available
    uint8_t digit[10];     // commands for 0..9
};

static const Brand BRANDS[] = {
    {"Samsung", P_SAMSUNG, 0x07, {0x02, 0x07, 0x0B, 0x0F, 0x12, 0x10, 0x01},
     {0x11, 0x04, 0x05, 0x06, 0x08, 0x09, 0x0A, 0x0C, 0x0D, 0x0E}},
    {"LG / Vizio", P_NEC, 0x04, {0x08, 0x02, 0x03, 0x09, 0x00, 0x01, 0x0B},
     {0x10, 0x11, 0x12, 0x13, 0x14, 0x15, 0x16, 0x17, 0x18, 0x19}},
    {"Sony", P_SONY, 0x01, {21, 18, 19, 20, 16, 17, 37}, {9, 0, 1, 2, 3, 4, 5, 6, 7, 8}},
    {"Philips", P_RC5, 0x00, {12, 16, 17, 13, 32, 33, -1}, {0, 1, 2, 3, 4, 5, 6, 7, 8, 9}},
};
static const int BRAND_COUNT = sizeof(BRANDS) / sizeof(BRANDS[0]);

static int brand = 0;
static int lastBtn = -1;  // for the on-screen flash; 100+d = digit d
static uint32_t lastAt = 0;
static bool rc5Toggle = false;

// ---------- sending ----------

static bool irBegin() {
    if (irReady) return true;
    rmt_config_t c = RMT_DEFAULT_CONFIG_TX(IR_PIN, IR_CH);
    c.clk_div = 80;  // 1 us ticks
    c.mem_block_num = 1;
    c.tx_config.carrier_en = true;
    c.tx_config.carrier_freq_hz = 38000;
    c.tx_config.carrier_duty_percent = 33;
    c.tx_config.carrier_level = RMT_CARRIER_LEVEL_HIGH;
    c.tx_config.idle_output_en = true;
    c.tx_config.idle_level = RMT_IDLE_LEVEL_LOW;
    if (rmt_config(&c) != ESP_OK || rmt_driver_install(IR_CH, 0, 0) != ESP_OK) return false;
    irReady = true;
    return true;
}

static void irEnd() {
    if (!irReady) return;
    rmt_driver_uninstall(IR_CH);
    irReady = false;
    pinMode(IR_PIN, OUTPUT);
    digitalWrite(IR_PIN, LOW);
}

static void setCarrier(uint32_t hz) {
    uint32_t period = 80000000UL / hz;  // APB ticks
    uint16_t high = period / 3, low = period - high;
    rmt_set_tx_carrier(IR_CH, true, high, low, RMT_CARRIER_LEVEL_HIGH);
}

// durations alternate mark, space, mark, ... in microseconds
static void sendDurations(const std::vector<uint16_t>& d) {
    std::vector<rmt_item32_t> items((d.size() + 1) / 2);
    for (size_t i = 0; i < d.size(); i += 2) {
        rmt_item32_t& it = items[i / 2];
        it.level0 = 1;
        it.duration0 = d[i];
        it.level1 = 0;
        it.duration1 = i + 1 < d.size() ? d[i + 1] : 0;
    }
    rmt_write_items(IR_CH, items.data(), items.size(), true);
}

static void pulseDistance(std::vector<uint16_t>& d, uint32_t bits, int n) {
    for (int i = 0; i < n; i++) {
        d.push_back(560);
        d.push_back((bits >> i) & 1 ? 1690 : 560);
    }
}

static void sendNecLike(bool samsung, uint8_t addr, uint8_t cmd) {
    setCarrier(38000);
    std::vector<uint16_t> d;
    d.push_back(samsung ? 4500 : 9000);
    d.push_back(4500);
    uint8_t addr2 = samsung ? addr : (uint8_t)~addr;
    uint32_t bits = addr | (uint32_t)addr2 << 8 | (uint32_t)cmd << 16 | (uint32_t)(uint8_t)~cmd << 24;
    pulseDistance(d, bits, 32);
    d.push_back(560);
    d.push_back(100);
    sendDurations(d);
}

static void sendSony(uint8_t addr, uint8_t cmd) {
    setCarrier(40000);
    std::vector<uint16_t> d;
    d.push_back(2400);
    d.push_back(600);
    uint32_t bits = (cmd & 0x7F) | (uint32_t)(addr & 0x1F) << 7;
    uint32_t total = 2400 + 600;
    for (int i = 0; i < 12; i++) {
        uint16_t m = (bits >> i) & 1 ? 1200 : 600;
        d.push_back(m);
        d.push_back(600);
        total += m + 600;
    }
    d.back() = 45000 - (total - 600);  // stretch the last gap: frames start every 45 ms
    for (int r = 0; r < 3; r++) sendDurations(d);  // Sony TVs want the frame 3 times
}

static void sendRc5(uint8_t addr, uint8_t cmd) {
    setCarrier(36000);
    rc5Toggle = !rc5Toggle;
    // 14 bits: start 1, field (1 = command < 64), toggle, 5 address, 6 command; MSB first
    uint16_t frame = 1 << 13 | (cmd < 64 ? 1 : 0) << 12 | (rc5Toggle ? 1 : 0) << 11 | (addr & 0x1F) << 6 | (cmd & 0x3F);
    // Manchester: 1 = space then mark, 0 = mark then space (889 us halves)
    std::vector<uint8_t> halves;
    for (int i = 13; i >= 0; i--) {
        bool one = (frame >> i) & 1;
        halves.push_back(one ? 0 : 1);
        halves.push_back(one ? 1 : 0);
    }
    std::vector<uint16_t> d;
    size_t i = 0;
    while (i < halves.size() && halves[i] == 0) i++;  // leading space is just idle
    while (i < halves.size()) {
        uint8_t lv = halves[i];
        uint16_t dur = 0;
        while (i < halves.size() && halves[i] == lv) {
            dur += 889;
            i++;
        }
        d.push_back(dur);
    }
    if (d.size() % 2) d.push_back(100);
    sendDurations(d);
}

static void sendCmd(int cmd) {
    if (cmd < 0) {
        flash("Not on this remote", AMBER, 1000);
        return;
    }
    if (!irBegin()) {
        flash("IR transmitter unavailable", RED);
        return;
    }
    const Brand& b = BRANDS[brand];
    switch (b.proto) {
        case P_NEC: sendNecLike(false, b.addr, cmd); break;
        case P_SAMSUNG: sendNecLike(true, b.addr, cmd); break;
        case P_SONY: sendSony(b.addr, cmd); break;
        case P_RC5: sendRc5(b.addr, cmd); break;
    }
}

// ---------- tool ----------

static void irEnter() {
    brand = constrain(prefs().getInt("ir_brand", 0), 0, BRAND_COUNT - 1);
    irBegin();
}

static void irLeave() { irEnd(); }

static bool irKey(const KeyEv& e) {
    if (isBack(e)) return false;
    char k = lower(e);
    int btn = -1;
    if (e.tab || k == 'b') {
        brand = (brand + 1) % BRAND_COUNT;
        prefs().putInt("ir_brand", brand);
        return true;
    }
    if (e.enter || k == 'p') btn = B_POWER;
    else if (isUp(e) || k == '=' || k == '+') btn = B_VOLUP;
    else if (isDown(e) || k == '-') btn = B_VOLDN;
    else if (k == 'm') btn = B_MUTE;
    else if (isRight(e) || k == ']') btn = B_CHUP;
    else if (isLeft(e) || k == '[') btn = B_CHDN;
    else if (k == 'i') btn = B_INPUT;
    if (btn >= 0) {
        lastBtn = btn;
        lastAt = millis();
        sendCmd(BRANDS[brand].btn[btn]);
    } else if (e.ch >= '0' && e.ch <= '9') {
        lastBtn = 100 + (e.ch - '0');
        lastAt = millis();
        sendCmd(BRANDS[brand].digit[e.ch - '0']);
    }
    return true;
}

static bool irTick() {
    static bool lit = false;
    bool now = millis() - lastAt < 180;
    if (now != lit) {
        lit = now;
        return true;
    }
    return false;
}

static void button(M5Canvas& c, int x, int y, int w, int h, const char* label, const char* keyHint, bool lit,
                   uint16_t col) {
    if (lit) c.fillRoundRect(x, y, w, h, 5, col);
    else c.drawRoundRect(x, y, w, h, 5, col);
    c.setFont(UI_F_BOLD);
    c.setTextColor(lit ? BG : TEXT);
    c.setTextDatum(middle_center);
    c.drawString(label, x + w / 2, y + h / 2 - 4);
    c.setFont(UI_F_SMALL);
    c.setTextColor(lit ? BG : FAINT);
    c.drawString(keyHint, x + w / 2, y + h / 2 + 8);
    c.setTextDatum(top_left);
}

static void irDraw(M5Canvas& c) {
    c.fillScreen(BG);
    const uint16_t TEAL = rgb(120, 220, 200);
    header(c, "TV Remote", TEAL, String(BRANDS[brand].name) + "  (Tab)");
    bool lit = millis() - lastAt < 180;
    auto on = [&](int b) { return lit && lastBtn == b; };
    button(c, 4, 20, 74, 32, "Power", "Enter", on(B_POWER), RED);
    button(c, 83, 20, 74, 32, "Mute", "M", on(B_MUTE), TEAL);
    button(c, 162, 20, 74, 32, "Input", "I", on(B_INPUT), TEAL);
    button(c, 4, 56, 74, 32, "Vol +", "; or +", on(B_VOLUP), BLUE);
    button(c, 4, 92, 74, 32, "Vol -", ". or -", on(B_VOLDN), BLUE);
    button(c, 162, 56, 74, 32, "Ch +", "/ or ]", on(B_CHUP), PURPLE);
    button(c, 162, 92, 74, 32, "Ch -", ", or [", on(B_CHDN), PURPLE);
    // digits + IR indicator in the middle
    c.setFont(UI_F_SMALL);
    c.setTextColor(DIM);
    c.setTextDatum(top_center);
    c.drawString("0-9 channel", 120, 60);
    c.drawString("digits", 120, 72);
    if (lit && lastBtn >= 100) {
        c.setFont(&fonts::FreeSansBold18pt7b);
        c.setTextColor(TEAL);
        c.drawString(String(lastBtn - 100), 120, 88);
    } else {
        c.fillCircle(120, 104, 7, lit ? RED : PANEL);  // the "IR LED"
        c.drawCircle(120, 104, 10, lit ? RED : PANEL);
    }
    c.setTextDatum(top_left);
}

const Tool IRREMOTE = {"Remote", rgb(120, 220, 200), irEnter, irLeave, irKey, irTick, irDraw, nullptr};

}  // namespace tools
