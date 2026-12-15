// The CYD-S3 for TinyDeck Home: the Hosyond ESP32-S3 2.8" IPS board (ESP32-S3 N16R8; sold as
// ES3C28P / "2.8_ESP32S3"), under the names lgfx_cyd.h gives the classic CYD's (tft, touchXY, ...).
//
//   ILI9341V 240x320 IPS   SPI2: SCK 12, MOSI 11, MISO 13, CS 10, DC 46; reset = the chip's EN;
//                          backlight 45 (PWM, high = on); BGR, colours inverted (an IPS panel)
//   FT6336G touch          I2C: SDA 16, SCL 15, INT 17, RST 18, address 0x38 (FT5x06 protocol)
//   link (UART connector)  IO43 / IO44 (UART0; the board's USB is the S3's own, so nothing else
//                          drives them)
//   also on the board      microSD (SDMMC 38-41, 47, 48), audio (I2S 4-8, amp 1), RGB LED 42,
//                          battery sense 9, spare IO 2, 3, 14, 21
//
// Capacitive: no calibration. The touch's axes follow the panel's rotation; which way up the deck
// holds the board is kept in NVS ("cyds3"/"flip": turned 180 from the usual), set from the waiting screen.
#pragma once
#include <Arduino.h>
#include <LovyanGFX.hpp>
#include <Preferences.h>
#include "cyd_s3_board.h"

#ifndef DISPLAY_HZ
#define DISPLAY_HZ 80000000
#endif
#define CYD_W 320
#define CYD_H 240
#define CYD_ROTATION (s3_rot180 ? 1 : 3)   // 3: the way the deck holds it
#define CYD_BOARD_NAME "CYD-S3 (ESP32-S3 2.8 IPS)"
#define CYD_BACKLIGHT(pct) ((uint8_t)(8 + (pct) * 247 / 100))   // the IPS panel goes dark below ~8
#define CYD_DOUBLE_FRAME 1   // home's icons made ahead while idle (the masks live in PSRAM)
#define CYD_FRAMES 1         // whole frames in PSRAM, drawn on core 1 and sent from core 0 (main.cpp)
#define CYD_LINK_A 43        // the UART connector's two data pins (either way round: see main.cpp)
#define CYD_LINK_B 44
#define CYD_CAPACITIVE 1

static bool s3_rot180;

// the panel, its backlight and touch: the board file every CYD-S3 program shares
class LGFX : public cyds3::Device {};
static LGFX tft;
static uint32_t displayHz = DISPLAY_HZ;
static const char *displayCheckLog80 = "-", *displayCheckLog40 = "-";

// Can this display take pixels this fast? Write a pattern, read it back (reads run slower, so they are
// trustworthy), compare. Wrong pixels mean the panel or wiring can't keep up.
static bool displayCheck(uint32_t hz)
{
    tft.setWriteHz(hz);
    const int W = 160, H = 8;
    static uint16_t out[W * H], in[W * H];
    uint32_t seed = 0x1234567u ^ hz;
    for (int i = 0; i < W * H; i++) { seed = seed * 1664525u + 1013904223u; out[i] = (uint16_t)(seed >> 16); }
    tft.pushImage(0, 0, W, H, out);
    tft.readRect(0, 0, W, H, in);
    int bad = 0;
    for (int i = 0; i < W * H; i++) {
        uint16_t a = out[i], b = in[i];
        int dr = (a >> 11) - (b >> 11), dg = ((a >> 5) & 63) - ((b >> 5) & 63), db = (a & 31) - (b & 31);
        if (dr < -1 || dr > 1 || dg < -1 || dg > 1 || db < -1 || db > 1) bad++;
    }
    return bad <= W * H / 200;
}
static void pickDisplaySpeed()
{
    displayHz = 40000000;
    bool fast = DISPLAY_HZ > 40000000 && displayCheck(DISPLAY_HZ);
    bool safe = displayCheck(40000000);
    displayCheckLog80 = fast ? "pass" : "FAIL";
    displayCheckLog40 = safe ? "pass" : "FAIL";
    if (fast && safe) displayHz = DISPLAY_HZ;
    tft.setWriteHz(displayHz);
}
static Preferences prefs;
static bool calOk = true;

// which way up: read before tft.init() (CYD_ROTATION uses it)
static void touch_begin()
{
    prefs.begin("cyds3", true);
    s3_rot180 = prefs.getBool("flip", false);   // ("rot180", the first build's, meant the other way: left behind)
    prefs.end();
}
// The landscape rotation, with the panel refreshing its rows in their own order. LovyanGFX's MADCTL for
// rotation 3 (0xB8: MV MY ML, BGR) sets ML, which turns the refresh the other way; frames go in the panel's
// row order with ML clear (main.cpp, sendTurned), and flipping ML twice a frame made the moving parts
// flicker like the backlight (rows refreshed twice, or missed). So ML stays clear: 0xA8 (rotation 3) and
// 0x6C (rotation 1, LovyanGFX's own) differ from 0x08 (portrait, for the frames) only in how pixels are
// addressed.
static void s3_rotate()
{
    tft.setRotation(CYD_ROTATION);   // (LovyanGFX's own state: the size, the touch's mapping)
    tft.startWrite();
    tft.writeCommand(0x36);
    tft.writeData(s3_rot180 ? 0x6C : 0xA8);
    tft.endWrite();
}
static void frameIdle();   // main.cpp: the frame being sent finishes first
static void s3_set_rot180(bool on)
{
    s3_rot180 = on;
    prefs.begin("cyds3", false);
    prefs.putBool("flip", on);
    prefs.end();
    frameIdle();
    s3_rotate();
}
// one finger, in screen coordinates (the panel's rotation applied)
static bool touchXY(int *x, int *y)
{
    lgfx::touch_point_t tp;
    if (!tft.getTouch(&tp, 1)) return false;
    *x = tp.x < 0 ? 0 : tp.x >= CYD_W ? CYD_W - 1 : tp.x;
    *y = tp.y < 0 ? 0 : tp.y >= CYD_H ? CYD_H - 1 : tp.y;
    return true;
}
