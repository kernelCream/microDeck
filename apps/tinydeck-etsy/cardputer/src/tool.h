#pragma once
// Shared pieces for writing a tool. Each tool lives in its own tool_*.cpp and
// exports one `Tool` description.
#include <M5Cardputer.h>
#include <Preferences.h>
#include "app.h"
#include "ui.h"

namespace tools {

// The UI palette (M5GFX also defines global RED, BLUE...; these win inside tools).
using ui::AMBER;
using ui::BG;
using ui::BLUE;
using ui::DIM;
using ui::FAINT;
using ui::GREEN;
using ui::ORANGE;
using ui::PANEL;
using ui::PURPLE;
using ui::RED;
using ui::SELBG;
using ui::TEXT;

struct Tool {
    const char* name;
    uint16_t color;
    void (*enter)();
    void (*leave)();
    bool (*key)(const KeyEv& e);  // return false to close the tool
    bool (*tick)();               // called every loop while open; true = redraw
    void (*draw)(M5Canvas& c);    // full screen, 240x135
    bool (*awake)();              // nullptr = normal dimming
};

extern const Tool LEVEL, CALC, NOTES, TIMER, WIFI, SOUND, IRREMOTE, RANDOM, LIGHT;

// Helpers
char typed(const KeyEv& e);       // printable character typed (space included), else 0
bool isBack(const KeyEv& e);      // Esc, Del/Backspace or ` (tools that don't take typing)
bool isUp(const KeyEv& e);        // fn+; or ;
bool isDown(const KeyEv& e);
bool isLeft(const KeyEv& e);
bool isRight(const KeyEv& e);
char lower(const KeyEv& e);       // lowercase typed char
void beep(uint16_t freq, uint32_t ms);  // ignored while the mic is in use
extern bool micActive;            // set by the Sound tool (mic and speaker share I2S)
Preferences& prefs();             // NVS namespace "tools"
void header(M5Canvas& c, const String& title, uint16_t color, const String& hint = "");
void footer(M5Canvas& c, const String& text);  // dim hint line at the bottom
void flash(const String& msg, uint16_t color = 0xFFFF, uint32_t ms = 2000);  // toast

// Countdown alarm (the Timer tool keeps ticking while closed).
void timerBackground();
bool timerRinging();
void timerSilence();
bool timerRunning();

}  // namespace tools
