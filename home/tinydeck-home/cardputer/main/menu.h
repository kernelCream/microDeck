// A menu page (mirrored on the CYD as big touch rows), and a text-entry page.
#pragma once
#include "app.h"
#include "view_menu.h"
#include <string>
#include <vector>
#include <functional>

struct MenuItem {
    std::string label;
    std::function<std::string()> value;   // shown on the right; "\x01"/"\x02" draws a switch on/off
    std::function<void(int)> change;      // left/right (and Enter, if there's no action)
    std::function<void()> action;         // Enter
    uint8_t flags = 0;                    // MI_*
};

class MenuPage : public Page {
public:
    MenuPage(const char *title, int icon, uint16_t acc) : title_(title), icon_(icon), acc_(acc) {}
    std::vector<MenuItem> items;
    std::function<void()> on_tick;        // called ~5 times a second (to refresh values)
    std::function<bool(const kbd::Event &)> on_key;   // extra keys; true: handled
    uint8_t page_id() override { return P_MENU; }
    int icon() override { return icon_; }
    uint16_t accent() override { return acc_; }
    void enter() override;
    void key(const kbd::Event &e) override;
    void touch(uint8_t action, uint8_t index) override;
    void tick(float dt) override;
    void draw(Gfx &g) override;
    void sync(bool all) override;
    bool animating() override { return fabsf(hl_ - sel_) > 0.01f; }
    void set_title(const std::string &t) { title_ = t; }
    int sel() const { return sel_; }
    void select(int i) { if (i >= 0 && i < (int)items.size()) sel_ = i; }

protected:
    void build(MenuView &m);
    void move(int d);
    std::string title_;
    int icon_;
    uint16_t acc_;
    int sel_ = 0, top_ = 0;
    float hl_ = 0, t_ = 0;
    uint32_t last_hash_ = 0;
};

// one line of text, typed on the keyboard (Wi-Fi passwords, SSH hosts...)
class TextInputPage : public Page {
public:
    TextInputPage(const char *title, const char *hint, std::string initial, bool secret, std::function<void(const std::string &)> done)
        : title_(title), hint_(hint), text_(std::move(initial)), secret_(secret), done_(std::move(done)) {}
    uint8_t page_id() override { return P_TEXT; }
    void key(const kbd::Event &e) override;
    void draw(Gfx &g) override;
    void sync(bool all) override;
    void tick(float dt) override { t_ += dt; }
    bool animating() override { return true; }   // the caret blinks

private:
    std::string title_, hint_, text_;
    bool secret_, shown_ = false;
    std::function<void(const std::string &)> done_;
    float t_ = 0;
};

// a page of text (results, help, about): scrolls with up/down
class TextPage : public Page {
public:
    TextPage(const char *title, std::string body, int icon = -1) : title_(title), body_(std::move(body)), icon_(icon) {}
    uint8_t page_id() override { return P_TEXT; }
    int icon() override { return icon_; }
    void key(const kbd::Event &e) override;
    void draw(Gfx &g) override;
    void sync(bool all) override;
    void set_body(const std::string &b) { body_ = b; dirty_ = true; }
    void touch(uint8_t action, uint8_t index) override;

private:
    std::string title_, body_;
    int icon_, scroll_ = 0;
    bool dirty_ = true;
};
