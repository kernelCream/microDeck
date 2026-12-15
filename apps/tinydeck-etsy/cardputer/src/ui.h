#pragma once
#include <M5Cardputer.h>
#include "app.h"

namespace ui {

constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3);
}

constexpr uint16_t BG = rgb(12, 12, 14);
constexpr uint16_t PANEL = rgb(32, 32, 38);
constexpr uint16_t SELBG = rgb(48, 46, 56);
constexpr uint16_t TEXT = rgb(240, 240, 240);
constexpr uint16_t DIM = rgb(150, 150, 160);
constexpr uint16_t FAINT = rgb(90, 90, 100);
constexpr uint16_t ORANGE = rgb(241, 100, 30);  // Etsy orange
constexpr uint16_t RED = rgb(240, 70, 60);
constexpr uint16_t AMBER = rgb(255, 180, 40);
constexpr uint16_t GREEN = rgb(80, 210, 120);
constexpr uint16_t BLUE = rgb(90, 170, 255);
constexpr uint16_t PURPLE = rgb(195, 130, 255);

constexpr int W = 240;
constexpr int H = 135;
constexpr int HEADER_H = 16;
constexpr int ROW_H = 29;
constexpr int ROWS = (H - HEADER_H - 1) / ROW_H;  // 4 rows
constexpr int DOC_LINE_H = 13;
constexpr int DOC_LINES = (H - HEADER_H - 2) / DOC_LINE_H;
constexpr int PAY_SUM_H = 15;  // totals strip above the payout list
constexpr int PAY_ROW_H = 15;
constexpr int PAY_ROWS = (H - HEADER_H - 1 - PAY_SUM_H) / PAY_ROW_H;

inline int rowsFor(int tab) { return tab == TAB_PAYOUTS ? PAY_ROWS : ROWS; }
uint16_t shipStateColor(uint8_t s);
String firstLine(const String& s);                       // up to the first newline
String itemsSummary(int n, const String& firstTitle);   // "3 items - Mug": a list row's second line
String shipStateShort(const ShipRow& r);                 // "In transit", "Delivered Nov 22"...

// Fonts shared with the tools
#define UI_F_BODY (&fonts::efontJA_12)
#define UI_F_BOLD (&fonts::efontJA_12_b)
#define UI_F_SMALL (&fonts::efontJA_10)

void begin();
void render();
M5Canvas& gfx();  // the 240x135 sprite everything draws into

// Drawing helpers (also used by the tools)
String fit(const String& s, int maxW);  // truncate with ".." in the current font
void drawTitleBar(const String& title, const String& right = "");
void drawCentered(const String& text, int y, const lgfx::IFont* f, uint16_t color);
void drawScrollbar(int y0, int h, int total, int visible, int first);
int drawStatusRight(int rightX);  // battery / clock / sync state; returns where it ends
void setBrightness(uint8_t b);

// Document builders
// `row` adds delivery tracking for shipped orders (nullptr for open ones).
void buildDetail(const Order& o, int idx, int count, const ShipRow* row);
void docAdd(const String& text, uint16_t color = TEXT, uint8_t style = 0, int indent = 0);
void docClear();

}  // namespace ui
