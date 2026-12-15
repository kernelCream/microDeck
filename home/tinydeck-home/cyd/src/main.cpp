// TinyDeck Home, the CYD: the big screen and touch of the TinyDeck's home and tools. It draws its own
// view of whatever page the Cardputer is on (no pixels cross the wire), sends touches back, lends its
// radios, and switches itself into the other firmwares' CYD sides when asked.
#include "lgfx_cyd.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_heap_caps.h"
#include "link.h"
#include <algorithm>
#include "view_cyd.h"
#include "vtdraw.h"
#include "radio.h"
#include "view_sys.h"
#include "view_saver.h"
#include "view_files.h"
#include "tdk_return_cyd.h"
#include "view_install.h"
#include "esp_image_format.h"

// System (sys_cyd.cpp)
extern SysBoard g_sysb;
extern uint32_t g_cyd_rx, g_cyd_tx, g_cyd_frames_in, g_cyd_link_errors, g_cyd_ui_frames, g_cyd_ui_busy_us, g_display_hz, g_cyd_baud;
void sys_cyd_start();
void sys_cyd_tick(bool active);

namespace F2 = lgfx::fonts;
static Screen screen(320, 240, 24);

#ifdef CYD_FRAMES
// Whole frames on two cores (the CYD-S3). Core 1 (the loop) draws in fast internal strips and builds the
// frame in PSRAM (two full frames there: Screen::begin_frames); core 0 (pusherTask) sends the frame before
// meanwhile. The panel's DMA can't read PSRAM safely (the cache isn't written back for it), so core 0 copies
// each 24-row piece into one of two small internal buffers and sends it by DMA while copying the next: the
// copy is several times faster than the panel's 80 MHz SPI, so it is hidden. Only strips that changed go.
static const int BOUNCE_ROWS = 24;
static uint16_t *bounce[2];
static QueueHandle_t pushQ;
static SemaphoreHandle_t pushFree;   // given while no frame is being sent
static volatile uint32_t pushUs, pushRows;   // the last frame's sending time and size (the USB log)
struct PushJob { const uint16_t *frame; uint32_t mask; int band; };

// Where the panel's refresh is: its scan line (ILI9341V 45h: the line's high byte, then its low byte; no dummy
// byte first, unlike the Cardputer's ST7789). It climbs ~38 us a row to 320 and a short porch, then starts
// again (~79 Hz). Two reads that agree are believed (a line that ticks over between the bytes reads wrong).
static int s3_scanline_once()
{
    uint32_t sl = tft.getPanel()->readCommand(0x45, 0, 2);
    return (int)(((sl & 0xFF) << 8 | (sl >> 8 & 0xFF)) & 0x3FF);
}
static int s3_scanline()
{
    int a = s3_scanline_once();
    for (int k = 0; k < 4; k++) {
        int b = s3_scanline_once();
        if (b >= a && b - a <= 8) return b;
        a = b;
    }
    return a;
}

// The panel is portrait: it refreshes its own rows, one after another, and each of them is a column of the
// landscape picture. A frame written row by row in landscape always had the refresh sweeping across it
// somewhere, so anything moving sideways (the dock, the carousel) showed a seam: old on one side, new on
// the other. So frames go in the panel's own row order (turned, a piece at a time, as the Cardputer sends
// its own), from its first row to its last, started when the refresh can't meet them on the way, so each
// refresh shows all of one frame:
//   written faster than the refresh shows rows (a narrow change, the dock alone): started as the refresh
//   nears the bottom; the write is ahead of it the whole way down the next refresh
//   written slower (a whole frame: ~52 us a row against the refresh's ~38.7): started just after the
//   refresh has passed the top; it stays ahead, and the next refresh only reaches the rows after they're done
static bool turned;                   // the refresh could be timed at start: frames go turned
static float refreshLineUs = 44.0f;   // how long the refresh spends on one of the panel's rows
static int refreshLines = 330;        // the rows one refresh goes through, the porch's included
static int refreshUs;
static volatile uint32_t turnWaitUs, turnWriteUs;   // the last turned frame: waiting for its moment, and writing
static volatile int turnStartLine;
static volatile float turnRowUs;
static void measureRefresh()
{
    int hi = 0, wraps = 0, last = s3_scanline();
    int64_t t0 = esp_timer_get_time(), first = 0, lastWrap = 0;
    while (wraps < 5 && esp_timer_get_time() - t0 < 200000) {
        int v = s3_scanline();
        if (v > hi) hi = v;
        if (v < last - 100) { lastWrap = esp_timer_get_time(); if (!wraps) first = lastWrap; wraps++; }
        last = v;
    }
    turned = wraps >= 3 && hi >= 300 && hi < 400;
    if (turned) {
        refreshLines = hi + 1;
        refreshUs = (int)((lastWrap - first) / (wraps - 1));
        refreshLineUs = (float)refreshUs / refreshLines;
    }
}
static void sendTurned(const uint16_t *frame, int ya, int yb)
{
    const int PH = CYD_W;                  // the panel's rows (portrait height)
    bool flip = s3_rot180;                 // landscape rotation 1 (else 3)
    int w = yb - ya, pxa = flip ? CYD_H - yb : ya;   // the landscape rows that changed: the panel's columns
    // a row's writing time (the turning and the pieces' gaps measured at ~4.5 us a row), against the refresh's
    float rowUs = w * 16.0f / (displayHz / 1e6f) + 4.5f, L = refreshLineUs;
    int N = refreshLines, lo, hi;   // start while the scan line is in [lo, hi)
    if (rowUs < L) {   // faster: late in the refresh, so the write never passes it before it starts again
        lo = (int)(N * (1 - rowUs / L)) + 8;
        if (lo > N - 4) lo = N - 4;
        hi = N;
    } else {           // slower: early in the refresh, so the next one never catches the write up
        lo = 2;
        hi = (int)(N - (PH - 1) * (rowUs / L - 1)) - 20;
        if (hi < 12) hi = 12;   // (slower still, at 40 MHz: the bottom rows may tear; as before, no worse)
    }
    int64_t t0 = esp_timer_get_time();
    int s0 = s3_scanline();
    while ((s0 < lo || s0 >= hi) && esp_timer_get_time() - t0 < refreshUs + 2000) s0 = s3_scanline();
    int64_t t1 = esp_timer_get_time();
    turnWaitUs = (uint32_t)(t1 - t0), turnStartLine = s0, turnRowUs = rowUs;
    // The panel turned to its own rotation by its commands alone (MADCTL 0x08: portrait, BGR), not by
    // tft.setRotation: LovyanGFX's rotation stays landscape the whole time, so a touch read on the other core
    // meanwhile is mapped as always (it had to wait for the frame before: the finger read in jerks).
    lgfx::IBus *bus = ((lgfx::Panel_Device *)tft.getPanel())->getBus();
    tft.startWrite();
    tft.writeCommand(0x36);
    tft.writeData(0x08);
    int k = 0;
    for (int py = 0; py < PH; k ^= 1) {   // the panel's rows, first to last, 16 a piece
        int rows = PH - py < 16 ? PH - py : 16;
        uint16_t *b = bounce[k];   // (the other piece is still on its way)
        for (int r = 0; r < rows; r++) {
            uint16_t *dst = b + r * w;
            int y = py + r;
            if (!flip) {   // the panel's (px, y) is the picture's (W - 1 - y, px)
                const uint16_t *src = frame + (CYD_W - 1 - y) + pxa * CYD_W;
                for (int c = 0; c < w; c++, src += CYD_W) dst[c] = *src;
            } else {       // the panel's (px, y) is the picture's (y, H - 1 - px)
                const uint16_t *src = frame + y + (CYD_H - 1 - pxa) * CYD_W;
                for (int c = 0; c < w; c++, src -= CYD_W) dst[c] = *src;
            }
        }
        tft.waitDMA();   // the other piece is out
        tft.writeCommand(0x2A);   // columns
        tft.writeData16(pxa);
        tft.writeData16(pxa + w - 1);
        tft.writeCommand(0x2B);   // rows
        tft.writeData16(py);
        tft.writeData16(py + rows - 1);
        tft.writeCommand(0x2C);   // the pixels (already in the panel's byte order)
        bus->writeBytes((const uint8_t *)b, (uint32_t)w * rows * 2, true, true);
        py += rows;
    }
    tft.waitDMA();
    tft.endWrite();
    s3_rotate();   // the same rotation: the landscape MADCTL again (ML clear as during the frame), the window forgotten
    turnWriteUs = (uint32_t)(esp_timer_get_time() - t1);
}

static void pusherTask(void *)
{
    PushJob j;
    for (;;) {
        xQueueReceive(pushQ, &j, portMAX_DELAY);
        uint32_t t0 = micros(), rowsSent = 0;
        if (turned) {   // the rows from the first changed strip to the last, in the panel's own order
            int lo = 32, hi = -1;
            for (int b = 0; b < 32 && b * j.band < CYD_H; b++)
                if (j.mask & (1u << b)) { if (b < lo) lo = b; hi = b; }
            if (hi >= 0) {
                int ya = lo * j.band, yb = (hi + 1) * j.band > CYD_H ? CYD_H : (hi + 1) * j.band;
                sendTurned(j.frame, ya, yb);
                rowsSent = yb - ya;
            }
            pushUs = micros() - t0, pushRows = rowsSent;
            xSemaphoreGive(pushFree);
            continue;
        }
        tft.startWrite();
        int k = 0;
        for (int b = 0; b < 32 && b * j.band < CYD_H; b++) {
            if (!(j.mask & (1u << b))) continue;
            int y0 = b * j.band, y1 = y0 + j.band;
            while (b + 1 < 32 && (j.mask & (1u << (b + 1))) && y1 < CYD_H) b++, y1 += j.band;   // runs of strips in one go
            if (y1 > CYD_H) y1 = CYD_H;
            rowsSent += y1 - y0;
            for (int y = y0; y < y1; y += BOUNCE_ROWS, k ^= 1) {
                int rows = y1 - y < BOUNCE_ROWS ? y1 - y : BOUNCE_ROWS;
                memcpy(bounce[k], j.frame + y * CYD_W, (size_t)rows * CYD_W * 2);   // (the DMA of the other is running)
                tft.waitDMA();   // the other's done, and the SPI unit out of DMA mode
                tft.pushImageDMA(0, y, CYD_W, rows, (const lgfx::swap565_t *)bounce[k]);
            }
        }
        tft.waitDMA();
        tft.endWrite();
        pushUs = micros() - t0, pushRows = rowsSent;
        xSemaphoreGive(pushFree);
    }
}
// Screen's sink: waits for the frame before to be sent (so the one drawn next is free), then hands this one over
static void frameSink(const uint16_t *frame, uint32_t mask, int band)
{
    xSemaphoreTake(pushFree, portMAX_DELAY);
    PushJob j = {frame, mask, band};
    xQueueSend(pushQ, &j, portMAX_DELAY);
}
static bool framesBegin()
{
    uint16_t *fa = (uint16_t *)heap_caps_malloc(CYD_W * CYD_H * 2, MALLOC_CAP_SPIRAM);
    uint16_t *fb = (uint16_t *)heap_caps_malloc(CYD_W * CYD_H * 2, MALLOC_CAP_SPIRAM);
    for (auto &b : bounce) b = (uint16_t *)heap_caps_malloc(CYD_W * BOUNCE_ROWS * 2, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
    if (!fa || !fb || !bounce[0] || !bounce[1]) { free(fa), free(fb), free(bounce[0]), free(bounce[1]); return false; }
    pushQ = xQueueCreate(1, sizeof(PushJob));
    pushFree = xSemaphoreCreateBinary();
    xSemaphoreGive(pushFree);
    measureRefresh();   // the refresh's timing (turned frames need it; without it, frames go as before)
    xTaskCreatePinnedToCore(pusherTask, "push", 4096, nullptr, 5, nullptr, 0);
    return screen.begin_frames(&tft, fa, fb, frameSink);
}
#endif
// before using the panel directly (debug screens, VCOM, rotation): the frame being sent finishes first
static void frameIdle()
{
#ifdef CYD_FRAMES
    if (pushFree) { xSemaphoreTake(pushFree, portMAX_DELAY); xSemaphoreGive(pushFree); }
#endif
    tft.waitDMA();
}
static Status S;
static CydData D;
static CydHomeAnim homeAnim;
static float launchT = 0;
static int launchApp = -1;
static bool haveStatus = false;
static uint32_t lastHeard = 0;

// ---------------------------------------------------------------- the link
void radio_send(uint8_t type, const void *p, int n)
{
    static uint8_t buf[LINK_MAX + 8];
    int len = link_frame(buf, type, p, n);
    Serial.write(buf, len);
    g_cyd_tx += len;
}
static void send(uint8_t type, const void *p, int n) { radio_send(type, p, n); }
static void touchMsg(uint8_t action, uint8_t index)
{
    uint8_t m[3] = {D.page.page, action, index};
    send(L_TOUCH, m, 3);
}

// the SSH terminal (allocated only while it's on show)
static vt::Term *term;
static vt::Palette pal;
static void term_reply(void *, const char *, size_t) {}

// The app slots. A classic CYD has one ("sd"). A CYD-S3 has "maps" and "notes" for those two apps and
// app0..app2 as a cache of the others run last: each slot's holder is kept in NVS ("slots": per slot its
// size, CRC, folder and when it last ran), so an app already in a slot starts with no copying.
struct SlotInfo { uint32_t size, crc, used; char dir[32]; };
#ifdef CYD_S3
static const char *const SLOTS[] = {"maps", "notes", "app0", "app1", "app2"};
#else
static const char *const SLOTS[] = {"sd"};
#endif
static const int NSLOTS = sizeof SLOTS / sizeof SLOTS[0];
static int launchSlot = -1;   // the slot holding the app the Cardputer is about to start
static bool slotInfo(int k, SlotInfo *si)
{
    prefs.begin("slots", true);
    bool ok = prefs.getBytes(SLOTS[k], si, sizeof *si) == sizeof *si;
    prefs.end();
    if (!ok) memset(si, 0, sizeof *si);
    return ok;
}
static void setSlotInfo(int k, const SlotInfo &si)
{
    prefs.begin("slots", false);
    prefs.putBytes(SLOTS[k], &si, sizeof si);
    prefs.end();
}
static uint32_t slotClock()   // what "when" means for the cache: a count that goes up with each start
{
    prefs.begin("slots", false);
    uint32_t c = prefs.getUInt("clock", 0) + 1;
    prefs.putUInt("clock", c);
    prefs.end();
    return c;
}
static const esp_partition_t *slotPart(int k) { return k >= 0 && k < NSLOTS ? esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, SLOTS[k]) : nullptr; }
static bool slotHolds(int k, uint32_t size, uint32_t crc)
{
    SlotInfo si;
    const esp_partition_t *p = slotPart(k);
    if (!p || !slotInfo(k, &si) || si.size != size || si.crc != crc) return false;
    uint8_t magic = 0;
    esp_partition_read(p, 0, &magic, 1);
    return magic == 0xE9;
}
// where an app's half goes: Maps and Notes to their own slots, any other to the cache slot used longest ago
static int slotFor(const char *dir, uint32_t size)
{
#ifdef CYD_S3
    if (!strcasecmp(dir, "Maps")) return 0;
    if (!strcasecmp(dir, "Notes")) return 1;
    int best = -1;
    uint32_t oldest = 0xFFFFFFFF;
    for (int k = 2; k < NSLOTS; k++) {
        const esp_partition_t *p = slotPart(k);
        if (!p || size > p->size) continue;
        SlotInfo si;
        if (!slotInfo(k, &si)) return k;   // never used: this one
        if (!strcasecmp(si.dir, dir)) return k;   // an older copy of the same app: its place
        if (si.used < oldest) oldest = si.used, best = k;
    }
    return best;
#else
    (void)dir, (void)size;
    return 0;
#endif
}

static void switch_to(int app)
{
    uint8_t a = (uint8_t)app;
    send(L_LAUNCH_OK, &a, 1);
    Serial.flush();
    if (app != LAUNCH_SD) return;   // nothing else has a CYD side now (Home's tools run here)
    const esp_partition_t *p = slotPart(launchSlot);
    if (!p) return;   // no half for it: stay here (the Cardputer app runs alone)
    uint8_t magic = 0;
    esp_partition_read(p, 0, &magic, 1);
    if (magic != 0xE9) return;
    SlotInfo si;
    frameIdle();   // (no frame half on the panel while flash is written and the chip restarts)
    if (slotInfo(launchSlot, &si)) { si.used = slotClock(); setSlotInfo(launchSlot, si); }
    esp_ota_set_boot_partition(p);
    delay(30);
    ESP.restart();
}

// ---------------------------------------------------------------- an SD app's half, over the link
// Two ways (link.h). Streamed (a CYD with PSRAM, when the Cardputer offers it): the whole image comes at the
// link's full speed into PSRAM, then it is written to the slot a 64 KB block at a time (a frame is drawn
// between blocks), each compared first and only erased and written if it differs. Or the old way: 4 KB at a
// time into flash, the Cardputer waiting for each. Writing flash stops interrupts for a moment, and a UART
// that is receiving then overflows: so nothing is written while data comes.
enum { SDM_IDLE, SDM_BLOCKS, SDM_STREAM, SDM_FLASH, SDM_DONE, SDM_FAIL };
static int sdMode;
static esp_ota_handle_t sdOta;
static const esp_partition_t *sdPart;
static uint32_t sdSize, sdCrc, sdOff;   // sdOff: written to flash so far (blocks), in PSRAM in order (streamed)
static uint32_t sdFlashed, sdAckedAt, sdAckMs, sdLastIn, sdRate;   // sdRate: bytes a second coming in
static uint8_t *sdImg;   // the streamed image (PSRAM)
static int sdSlot;
static char sdDir[32];
static uint8_t sdBuf[4096], sdCmp[4096];
static uint32_t sdBufLen;
// writing a streamed image (sdFlashStep): 32 KB pieces; the block at sdFlashed is erased and written up to sdPieceAt
static const uint32_t SD_PIECE = 32768;
static bool sdBlockErased;
static uint32_t sdPieceAt;
static void sdAck(uint8_t st, uint32_t off)
{
    uint8_t m[5] = {st, (uint8_t)off, (uint8_t)(off >> 8), (uint8_t)(off >> 16), (uint8_t)(off >> 24)};
    send(L_SD_ACK, m, 5);
}
static uint32_t rd32(const uint8_t *p) { return (uint32_t)p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static bool sdHeaderOk(const uint8_t *b) { return b[0] == 0xE9 && (b[12] | b[13] << 8) == CONFIG_IDF_FIRMWARE_CHIP_ID; }   // built for this chip?
static void sdForget(int k)   // the slot is being written: it holds nothing anyone should start
{
    prefs.begin("slots", false);
    prefs.remove(SLOTS[k]);
    prefs.end();
}
static void sdMessage(uint8_t type, const uint8_t *p, int len)
{
    if (type == L_SD_BEGIN && len >= 8) {
        uint32_t size = rd32(p), crc = rd32(p + 4);
        char dir[32] = "";
        uint8_t flags = 0;
        if (len >= 9 && len >= 9 + p[8]) {
            snprintf(dir, sizeof dir, "%.*s", p[8] < 31 ? p[8] : 31, (const char *)p + 9);
            if (len > 9 + p[8]) flags = p[9 + p[8]];
        }
        frameIdle();   // (flash is read and written below: never with a frame half sent)
        if (sdMode == SDM_BLOCKS) esp_ota_abort(sdOta);
        if (sdImg) { free(sdImg); sdImg = nullptr; }
        sdMode = SDM_IDLE;
        // already in a slot: nothing to copy
        for (int k = 0; k < NSLOTS; k++)
            if (slotHolds(k, size, crc)) { launchSlot = k; sdAck(SD_HAVE, size); return; }
        sdSlot = slotFor(dir, size);
        sdPart = slotPart(sdSlot);
        if (!sdPart) { sdAck(SD_FAIL, size > 0x200000 ? 1 : 0); return; }
        if (size > sdPart->size) { sdAck(SD_FAIL, 1); return; }
        snprintf(sdDir, sizeof sdDir, "%s", dir);
        sdSize = size; sdCrc = crc; sdOff = 0; sdBufLen = 0; sdFlashed = 0; sdBlockErased = false; sdAckedAt = 0; sdRate = 0;
        sdForget(sdSlot);
        if ((flags & SDF_STREAM) && (sdImg = (uint8_t *)heap_caps_malloc(size, MALLOC_CAP_SPIRAM)) != nullptr) {
            sdMode = SDM_STREAM;
            sdLastIn = millis();
            sdAck(SD_STREAM, 0);
            return;
        }
        if (esp_ota_begin(sdPart, size, &sdOta) != ESP_OK) { sdMode = SDM_FAIL; sdAck(SD_FAIL, 0); return; }
        sdMode = SDM_BLOCKS;
        sdAck(SD_READY, 0);
    } else if (type == L_SD_DATA && len > 4) {
        uint32_t off = rd32(p);
        int n = len - 4;
        if (sdMode == SDM_STREAM) {
            if (off == sdOff && off + n <= sdSize) {
                memcpy(sdImg + off, p + 4, n);
                sdOff += n;
                sdLastIn = millis();
                if (sdOff == sdSize) { sdAck(SD_STREAM, sdOff); sdMode = SDM_FLASH; }   // all in: the loop writes it
                else if (sdOff - sdAckedAt >= 4096) { sdAckedAt = sdOff; sdAck(SD_STREAM, sdOff); }
            } else if (millis() - sdAckMs > 30) {   // a gap: from where it stands (an old piece again: where that is)
                sdAckMs = millis();
                sdAck(off > sdOff ? SD_RESYNC : SD_STREAM, sdOff);
            }
            return;
        }
        if (sdMode == SDM_FLASH || sdMode == SDM_DONE) {   // our last ack was lost: it's all here
            if (millis() - sdAckMs > 30) { sdAckMs = millis(); sdAck(SD_STREAM, sdSize); }
            return;
        }
        if (sdMode != SDM_BLOCKS) { sdAck(SD_FAIL, 0); return; }
        uint32_t want = sdOff + sdBufLen;
        if (off != want) {
            if (off > want) sdAck(SD_RESYNC, want);   // something was lost: from there again
            return;                                   // (an old piece sent twice: ignored)
        }
        if (sdBufLen + n > sizeof sdBuf) { sdBufLen = 0; sdAck(SD_RESYNC, sdOff); return; }
        memcpy(sdBuf + sdBufLen, p + 4, n);
        sdBufLen += n;
        if (sdBufLen == sizeof sdBuf || sdOff + sdBufLen >= sdSize) {
            // the first block holds the image header: built for this chip? Say so now, not after the whole copy
            if (sdOff == 0 && sdBufLen >= 24 && !sdHeaderOk(sdBuf)) { esp_ota_abort(sdOta); sdMode = SDM_FAIL; sdAck(SD_FAIL, 0); return; }
            frameIdle();
            if (esp_ota_write(sdOta, sdBuf, sdBufLen) != ESP_OK) { esp_ota_abort(sdOta); sdMode = SDM_FAIL; sdAck(SD_FAIL, sdOff); return; }
            sdOff += sdBufLen;
            sdBufLen = 0;
            sdAck(SD_READY, sdOff);
        }
    } else if (type == L_SD_END) {
        switch (sdMode) {
            case SDM_FLASH: sdAck(SD_FLASH, sdFlashed); break;
            case SDM_DONE: sdAck(SD_DONE, sdSize); break;
            case SDM_STREAM: sdAck(SD_RESYNC, sdOff); break;
            case SDM_BLOCKS: {
                frameIdle();
                bool ok = sdOff == sdSize && esp_ota_end(sdOta) == ESP_OK;
                if (ok) {
                    SlotInfo si = {sdSize, sdCrc, slotClock(), {0}};
                    snprintf(si.dir, sizeof si.dir, "%s", sdDir);
                    setSlotInfo(sdSlot, si);
                    launchSlot = sdSlot;
                }
                sdMode = ok ? SDM_DONE : SDM_FAIL;
                sdAck(ok ? SD_DONE : SD_FAIL, sdOff);
                break;
            }
            default: sdAck(SD_FAIL, sdOff); break;
        }
    }
}
// A streamed image into its slot, a 64 KB block at a time, each compared first and only erased and written if
// it differs. Writing flash stops both cores (and PSRAM) for as long as it takes, so the frame on its way to
// the panel finishes first (else the panel shows half of one frame and half of the next meanwhile), and a block
// goes in steps with a frame drawn between them: the check and the erase, then its halves (~0.1 s each).
static bool sdBlockSame(uint32_t blk, uint32_t end)
{
    for (uint32_t o = blk; o < end; o += 4096) {
        uint32_t n = std::min<uint32_t>(4096, end - o);
        if (esp_partition_read(sdPart, o, sdCmp, n) != ESP_OK || memcmp(sdCmp, sdImg + o, n)) return false;
    }
    return true;
}
static bool sdWriteRange(uint32_t from, uint32_t to)
{
    for (uint32_t o = from; o < to; o += 4096) {
        uint32_t n = std::min<uint32_t>(4096, to - o);
        memcpy(sdBuf, sdImg + o, n);   // (flash is written from internal RAM: PSRAM is off while it writes)
        if (esp_partition_write(sdPart, o, sdBuf, n) != ESP_OK) return false;
    }
    return true;
}
static void sdFlashStep()
{
    if (sdMode != SDM_FLASH) return;
    frameIdle();
    uint32_t blk = sdFlashed, end = std::min<uint32_t>(blk + 65536, sdSize);
    bool ok, blockDone;
    if (!sdBlockErased) {   // the check, and the erase if it differs
        ok = blk || (sdSize >= 24 && sdHeaderOk(sdImg));
        blockDone = ok && sdBlockSame(blk, end);
        if (ok && !blockDone) {
            ok = esp_partition_erase_range(sdPart, blk, (end - blk + 4095) & ~4095u) == ESP_OK;
            sdBlockErased = true, sdPieceAt = blk;
        }
    } else {   // a piece of it
        uint32_t to = std::min(sdPieceAt + SD_PIECE, end);
        ok = sdWriteRange(sdPieceAt, to);
        sdPieceAt = to, blockDone = to == end;
    }
    lastHeard = millis();   // (the line was quiet on our side meanwhile)
    if (ok && !blockDone) return;
    sdBlockErased = false;
    if (ok && end < sdSize) { sdFlashed = end; sdAck(SD_FLASH, sdFlashed); return; }
    if (ok) {   // all of it: checked as the bootloader will
        esp_partition_pos_t pos = {(uint32_t)sdPart->address, (uint32_t)sdPart->size};
        esp_image_metadata_t md;
        ok = esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &md) == ESP_OK;
    }
    free(sdImg);
    sdImg = nullptr;
    if (ok) {
        sdFlashed = sdSize;
        SlotInfo si = {sdSize, sdCrc, slotClock(), {0}};
        snprintf(si.dir, sizeof si.dir, "%s", sdDir);
        setSlotInfo(sdSlot, si);
        launchSlot = sdSlot;
    }
    sdMode = ok ? SDM_DONE : SDM_FAIL;
    sdAck(ok ? SD_DONE : SD_FAIL, sdFlashed);
    lastHeard = millis();
}

// ---------------------------------------------------------------- the install page (P_INSTALL): Core 2's dial
static InstallMsg instMsg;
static float instT, instPct, instFlow;
static void installTick(float dt)
{
    static uint32_t rB, rT;
    uint32_t now = millis();
    if (sdMode == SDM_STREAM) {
        if (now - rT >= 150) {
            uint32_t r = (uint32_t)((sdOff - rB) * 1000ull / (now - rT));
            sdRate = sdRate ? (sdRate * 6 + r * 4) / 10 : r;
            rB = sdOff, rT = now;
        }
    } else rB = 0, rT = now;
    if (D.page.page != P_INSTALL) return;
    // the lane's clock: a flash write stops this screen for a moment, and the lane then carries on from where it
    // stood rather than jumping ahead
    instT += dt < 0.034f ? dt : 0.034f;
    float want;
    float sz = sdSize ? (float)sdSize : 1.0f;
    switch (sdMode) {
        case SDM_STREAM: want = 0.35f * sdOff / sz; break;
        case SDM_BLOCKS: want = sdOff / sz; break;
        case SDM_FLASH: want = 0.35f + 0.65f * (sdBlockErased ? sdPieceAt : sdFlashed) / sz; break;
        case SDM_DONE: want = 1; break;
        default: want = instMsg.core2 == C2_READY ? 1 : instMsg.pct2 / 100.0f; break;
    }
    // eased, and only ever forward (a new install starts it at 0): flash is written in pieces with a frame
    // between, so it climbs a little every ~0.1 s
    if (want > instPct) instPct = th::approach(instPct, want, 9, dt);
    // the lane flows from the moment the page opens until both halves are installed (Core 1 says how far it is)
    bool coming = (sdMode == SDM_STREAM || sdMode == SDM_BLOCKS) && now - sdLastIn < 250;
    bool busy = coming || sdMode == SDM_FLASH ||
                (instMsg.stage != IS_START && instMsg.stage != IS_FAIL && instMsg.core2 != C2_NONE && instMsg.core2 != C2_FAIL && sdMode != SDM_FAIL);
    instFlow = th::approach(instFlow, busy ? 1.0f : 0.0f, busy ? 9 : 16, dt);
    if (!busy && instFlow < 0.02f) instFlow = 0;
}
static void draw_install(Gfx &g)
{
    if (!instMsg.name[0]) return;   // until Core 1 says which app: nothing (not a frame of the wrong colour)
    inst::View v;
    char detail[48] = "", rate[24] = "", sub[24] = "";
    v.name = instMsg.name;
    v.accent = instMsg.accent ? instMsg.accent : th::INFO;
    v.t = instT, v.pct = instPct, v.flow = instFlow;
    if (instMsg.gap10 > 0) v.fit.gap = instMsg.gap10 / 10.0f, v.fit.off = instMsg.off10 / 10.0f;
    v.state = inst::CV_BUSY;
    if (sdMode == SDM_STREAM || sdMode == SDM_BLOCKS) {
        v.doing = "Receiving";
        inst::size_text(detail, sizeof detail, "", sdOff, sdSize);
        if (sdRate > 1024) inst::rate_text(rate, sizeof rate, sub, sizeof sub, sdRate, g_cyd_baud ? g_cyd_baud : LINK_BAUD);
    } else if (sdMode == SDM_FLASH) {
        v.doing = "Installing";
        inst::size_text(detail, sizeof detail, "", sdFlashed, sdSize);
    } else if (sdMode == SDM_FAIL || instMsg.core2 == C2_FAIL || instMsg.stage == IS_FAIL) {
        v.state = inst::CV_FAIL, v.doing = "Stopped";
        v.detail = instMsg.err[0] ? instMsg.err : "the copy didn't check out";
    } else if (sdMode == SDM_DONE || instMsg.core2 == C2_READY) {
        v.state = inst::CV_READY, v.pct = instPct, v.doing = "Ready";
        v.detail = instMsg.stage == IS_START ? "starting" : instMsg.stage == IS_WRITE ? "waiting for Core 1" : "";
    } else if (instMsg.core2 == C2_NONE) {
        v.state = inst::CV_NONE, v.doing = "Not needed", v.detail = "this app runs on Core 1";
    } else {
        v.state = inst::CV_WAIT, v.doing = "Waiting", v.detail = "Core 1 is getting ready";
    }
    if (detail[0]) v.detail = detail;
    if (rate[0]) v.rate = rate, v.rate_sub = sub;
    inst::draw_core2(g, v);
}

static bool filesCtx;   // the page on show came from Files
static uint32_t linkBaud = LINK_BAUD;
static bool homeListIn;   // the Cardputer's home list has come (until then, home isn't drawn: it would show the wrong apps)   // the link's speed now (a CYD-S3 can be asked for more)
static char aloneApp[44];   // an app runs on the Cardputer alone (no half for this CYD): its name
static uint32_t aloneAt;
#ifdef CYD_S3
static bool s3_swapped;            // the link's wires the other way round (RX IO43, TX IO44)
static int s3_touch_x = -1, s3_touch_y = -1;
// over the board's own USB (the link has UART0): "S" sends what the screen shows (what was last pushed to
// the panel, 320 x 240 RGB565 as sent), and each touch is reported - for checking the screen from the PC
static uint16_t *s3_shot;
static bool s3_stress;
static void s3_tune();
static void s3_shot_hook(int by, int w, int bh, const void *px)
{
    if (s3_shot && by >= 0 && by + bh <= CYD_H) memcpy(s3_shot + by * w, px, (size_t)w * bh * 2);
}
static void s3_usb_poll()
{
    while (USBSerial.available()) {
        int c = USBSerial.read();
        if (c == 'R' && s3_shot) {   // what was sent, then what the panel holds (read back over MISO)
            frameIdle();
            const uint16_t *sent = screen.shown() ? screen.shown() : s3_shot;
            static uint16_t *rb;
            if (!rb) rb = (uint16_t *)heap_caps_calloc(CYD_W * CYD_H, 2, MALLOC_CAP_SPIRAM);
            static uint16_t line[CYD_W];
            uint16_t *copy = (uint16_t *)heap_caps_malloc(CYD_W * CYD_H * 2, MALLOC_CAP_SPIRAM);
            if (copy) memcpy(copy, sent, CYD_W * CYD_H * 2);
            for (int y = 0; y < CYD_H; y++) {
                tft.readRect(0, y, CYD_W, 1, line);
                memcpy(rb + y * CYD_W, line, sizeof line);   // readRect gives the panel's byte order: as sent
            }
            USBSerial.setTxTimeoutMs(200);
            USBSerial.write((const uint8_t *)"READ\n", 5);
            for (size_t i = 0; i < (size_t)CYD_W * CYD_H * 2; i += 1024) USBSerial.write((const uint8_t *)(copy ? copy : sent) + i, 1024);
            for (size_t i = 0; i < (size_t)CYD_W * CYD_H * 2; i += 1024) USBSerial.write((const uint8_t *)rb + i, 1024);
            USBSerial.flush();
            USBSerial.setTxTimeoutMs(0);
            free(copy);
        }
        if (c == 'V') s3_tune();
        if (c == 'L') {   // the panel's refresh: its scan line's range, and how long one takes
            frameIdle();
            int lo = 9999, hi = -1, wraps = 0, last = s3_scanline(), n = 0;
            int64_t t0 = esp_timer_get_time(), first = 0, lastWrap = 0;
            while (esp_timer_get_time() - t0 < 300000) {
                int v = s3_scanline();
                n++;
                if (v < lo) lo = v;
                if (v > hi) hi = v;
                if (v < last - 100) { lastWrap = esp_timer_get_time(); if (!wraps) first = lastWrap; wraps++; }
                last = v;
            }
            USBSerial.printf("scanline %d..%d, %d reads, refresh every %d us (%d wraps), display %u MHz; frames %s (timed at start: %d us, %d rows, %.1f us a row), last send %u rows in %u us\n",
                             lo, hi, n, wraps > 1 ? (int)((lastWrap - first) / (wraps - 1)) : -1, wraps, (unsigned)(displayHz / 1000000),
                             turned ? "turned" : "as before", refreshUs, refreshLines, refreshLineUs, (unsigned)pushRows, (unsigned)pushUs);
            USBSerial.printf("last turned frame: waited %u us, started at line %d, wrote in %u us (%.1f us a row, %.1f planned)\n", (unsigned)turnWaitUs,
                             turnStartLine, (unsigned)turnWriteUs, turnWriteUs / 320.0f, (float)turnRowUs);
        }
        if (c == 'C' && screen.shown()) {   // a check: does the panel hold the frame last sent? (read back over MISO)
            frameIdle();
            static uint16_t line[CYD_W];
            const uint16_t *f = screen.shown();
            int bad = 0, firstX = -1, firstY = -1;
            for (int y = 0; y < CYD_H; y++) {
                tft.readRect(0, y, CYD_W, 1, line);
                for (int x = 0; x < CYD_W; x++) {
                    uint16_t a = f[y * CYD_W + x], b = line[x];
                    a = (uint16_t)(a >> 8 | a << 8), b = (uint16_t)(b >> 8 | b << 8);
                    int dr = (a >> 11) - (b >> 11), dg = ((a >> 5) & 63) - ((b >> 5) & 63), db = (a & 31) - (b & 31);
                    if (dr < -1 || dr > 1 || dg < -1 || dg > 1 || db < -1 || db > 1) { if (!bad++) firstX = x, firstY = y; }
                }
            }
            USBSerial.printf("check: %d of %d pixels differ from the frame sent (first at %d,%d), frames %s\n", bad, CYD_W * CYD_H, firstX, firstY,
                             turned ? "turned" : "as before");
        }
        if (c == 'X') {   // a test: frames turned (in step with the refresh) or as before
            frameIdle();
            turned = !turned;
            screen.invalidate();
            USBSerial.printf("frames %s\n", turned ? "turned" : "as before");
        }
        if (c == 'I') {   // what answers on the touch's I2C bus (SDA 16, SCL 15): the touch at 0x38, and any motion sensor
            char b[640];
            int k = snprintf(b, sizeof b, "I2C");
            for (int a = 0x08; a < 0x78; a++) {
                uint8_t v;
                if (lgfx::i2c::transactionRead(0, a, &v, 1, 100000).has_value()) k += snprintf(b + k, sizeof b - k, " %02x", a);
            }
            // the usual motion sensors' ID registers, where something answers at their addresses
            static const struct { uint8_t addr, reg; const char *name; } ID[] = {
                {0x6a, 0x00, "QMI8658"}, {0x6b, 0x00, "QMI8658"}, {0x68, 0x75, "MPU6xxx"}, {0x69, 0x75, "MPU6xxx"},
                {0x68, 0x00, "BMI"}, {0x69, 0x00, "BMI"}, {0x18, 0x0f, "LIS3DH/SC7A20"}, {0x19, 0x0f, "LIS3DH/SC7A20"},
                {0x6a, 0x0f, "LSM6"}, {0x6b, 0x0f, "LSM6"}, {0x18, 0xfd, "ES8311 codec: 83"}, {0x18, 0xfe, "ES8311 codec: 11"}};
            for (auto &d : ID) {
                uint8_t v;
                if (lgfx::i2c::readRegister(0, d.addr, d.reg, &v, 1, 100000).has_value())
                    k += snprintf(b + k, sizeof b - k, "\n  %02x reg %02x = %02x (%s?)", d.addr, d.reg, v, d.name);
            }
            USBSerial.printf("%s\n", b);
        }
        if (c == 'F') s3_stress = !s3_stress;   // a test: every frame resent in full (the worst case's timing)
        if (c == 'W') {   // wash: full-screen colours in turn for 90 s (an IPS panel lets go of a kept picture)
            static const uint16_t C[] = {0xFFFF, 0x0000, 0xF800, 0x07E0, 0x001F, 0xFFFF, 0x7BEF, 0x0000};
            frameIdle();
            for (uint32_t t0 = millis(), k = 0; millis() - t0 < 90000; k++) {
                tft.fillScreen(C[k % 8]);
                delay(400);
            }
            screen.invalidate();
        }
        if (c == 'S' && s3_shot) {
            frameIdle();
            USBSerial.write((const uint8_t *)"SHOT\n", 5);
            const uint8_t *p = (const uint8_t *)(screen.shown() ? screen.shown() : s3_shot);
            USBSerial.setTxTimeoutMs(200);   // someone is reading: let each piece wait for room
            for (size_t i = 0; i < (size_t)CYD_W * CYD_H * 2; i += 1024) USBSerial.write(p + i, 1024);
            USBSerial.flush();
            USBSerial.setTxTimeoutMs(0);
        }
    }
}
// VCOM, tuned for this panel: each glass is a little different from the maker's value (C7 BD), and off its
// best a still picture leaves a faint copy behind. The tuning screen shows patterns that flicker when VCOM
// is off; the user taps - / + until the flicker is least, and it's kept (NVS cyds3/vcom) and sent at start.
static uint8_t s3_vcom = 0xBD;
static void s3_send_vcom(uint8_t v)
{
    frameIdle();
    tft.startWrite();
    tft.writeCommand(0xC7);
    tft.writeData(v);
    tft.endWrite();
}
static void s3_tune_draw_value()
{
    char b[40];
    tft.fillRoundRect(100, 186, 120, 40, 12, 0x2104);
    tft.setTextDatum(lgfx::middle_center);
    tft.setTextColor(0xFFFF, 0x2104);
    tft.setFont(&fonts::FreeSansBold12pt7b);
    snprintf(b, sizeof b, "%d", (int)s3_vcom - 0xBD);
    tft.drawString(b, 160, 206);
}
static void s3_tune()
{
    frameIdle();
    tft.startWrite();
    // left: lines that alternate grey and black (flicker with line inversion); right: a fine checkerboard
    // (flicker with dot inversion); a plain mid grey between them
    for (int y = 0; y < CYD_H; y++) {
        for (int x = 0; x < 120; x++) tft.writePixel(x, y, (y & 1) ? 0x0000 : 0x8410);
        tft.drawFastHLine(120, y, 80, 0x8410);
        for (int x = 200; x < CYD_W; x++) tft.writePixel(x, y, ((x ^ y) & 1) ? 0x0000 : 0x8410);
    }
    tft.endWrite();
    tft.setFont(&fonts::FreeSansBold12pt7b);
    tft.setTextDatum(lgfx::middle_center);
    tft.fillRoundRect(60, 14, 200, 52, 12, 0x0000);
    tft.setTextColor(0xFFFF, 0x0000);
    tft.drawString("Least flicker?", 160, 30);
    tft.setFont(&fonts::DejaVu12);
    tft.drawString("tap - or +, then Done", 160, 54);
    tft.fillRoundRect(16, 186, 64, 40, 12, 0x4208);
    tft.fillRoundRect(240, 186, 64, 40, 12, 0x4208);
    tft.fillRoundRect(120, 120, 80, 36, 12, 0x0000);
    tft.setFont(&fonts::FreeSansBold12pt7b);
    tft.setTextColor(0xFFFF, 0x4208);
    tft.drawString("-", 48, 206);
    tft.drawString("+", 272, 206);
    tft.setTextColor(0xFFFF, 0x0000);
    tft.drawString("Done", 160, 138);
    s3_tune_draw_value();
    bool was = true;   // the finger that opened it is still down
    uint32_t t0 = millis();
    while (millis() - t0 < 300000) {
        int x, y;
        bool d = touchXY(&x, &y);
        if (d && !was) {
            t0 = millis();
            if (y >= 180 && x < 100 && s3_vcom > 0x80) { s3_vcom--; s3_send_vcom(s3_vcom); s3_tune_draw_value(); }
            else if (y >= 180 && x >= 220 && s3_vcom < 0xFF) { s3_vcom++; s3_send_vcom(s3_vcom); s3_tune_draw_value(); }
            else if (y >= 110 && y < 166 && x >= 110 && x < 210) break;
        }
        was = d;
        while (USBSerial.available()) {   // the PC can do it too: - + and . (done)
            int c = USBSerial.read();
            if (c == '-' && s3_vcom > 0x80) { s3_vcom--; s3_send_vcom(s3_vcom); s3_tune_draw_value(); }
            if (c == '+' && s3_vcom < 0xFF) { s3_vcom++; s3_send_vcom(s3_vcom); s3_tune_draw_value(); }
            if (c == '.') t0 = 0;
        }
        delay(15);
    }
    prefs.begin("cyds3", false);
    prefs.putUChar("vcom", s3_vcom);
    prefs.end();
    screen.invalidate();
}
static void s3_link_pins(bool sw)
{
    s3_swapped = sw;
    Serial.end();
    Serial.begin(LINK_BAUD, SERIAL_8N1, sw ? CYD_LINK_A : CYD_LINK_B, sw ? CYD_LINK_B : CYD_LINK_A);
    Serial.setRxFIFOFull(64);
}
#endif

static void onMessage(uint8_t type, const uint8_t *p, int len)
{
    if (type == L_SD_BEGIN || type == L_SD_DATA || type == L_SD_END) { lastHeard = millis(); sdMessage(type, p, len); return; }
    lastHeard = millis();
    switch (type) {
        case L_HELLO: break;
        case L_STATUS:
            if (len >= (int)sizeof(Status)) {
                ChipInfo mine = S.cyd;
                memcpy(&S, p, sizeof S);
                S.cyd = mine;
                if (aloneApp[0] && millis() - aloneAt > 3000) aloneApp[0] = 0;   // Home is back
                haveStatus = true;
                tft.setBrightness(CYD_BACKLIGHT(S.brightness_cyd));
                // the System page's history
                int i = D.hist_n % 90;
                const ChipInfo *ci[2] = {&S.cp, &S.cyd};
                for (int c = 0; c < 2; c++) {
                    D.cpu_hist[c][0][i] = ci[c]->cpu[0];
                    D.cpu_hist[c][1][i] = ci[c]->cpu[1];
                    D.heap_hist[c][i] = (uint16_t)(ci[c]->heap / 1024);
                    D.temp_hist[c][i] = ci[c]->temp_c10;
                }
                D.hist_n++;
            }
            break;
        case L_PAGE:
            if (len >= (int)sizeof(PageMsg)) {
                PageMsg m;
                memcpy(&m, p, sizeof m);
                if (m.page != D.page.page) {
                    // a menu or a text box opened from Files (its actions, a rename) keeps the Files look
                    bool from_files = D.page.page == P_FILES || D.page.page == P_FVIEW || (filesCtx && (D.page.page == P_MENU || D.page.page == P_TEXT));
                    filesCtx = (m.page == P_MENU || m.page == P_TEXT) && from_files;
                    if (m.page == P_SSH && !term) {
                        term = new vt::Term();
                        if (term) { term->init(27, 64); term->reply = term_reply; }
                    } else if (m.page != P_SSH && term) { delete term; term = nullptr; }
                    if (m.page == P_LAUNCH) launchT = 0;
                    if (m.page == P_INSTALL) {   // a new install: nothing of the last one shows
                        instT = instPct = instFlow = 0;
                        memset(&instMsg, 0, sizeof instMsg);
                        if (sdMode == SDM_DONE || sdMode == SDM_FAIL) sdMode = SDM_IDLE;
                    }
                    if (m.page == P_HOME || m.page == P_MORE) homeAnim.pos = (float)m.sel;   // between home and More Apps: no slide
                }
                D.page = m;
                if (m.page == P_LAUNCH) launchApp = m.sel;
            }
            break;
        case L_MENU: menu_unpack(D.menu, p, len); break;
        case L_TOAST:
            if (len >= 2) {
                D.toast_kind = p[0];
                D.toast_t = p[1] / 10.0f;
                snprintf(D.toast, sizeof D.toast, "%.*s", len - 2 < 63 ? len - 2 : 63, (const char *)p + 2);
            }
            break;
        case L_APS:
            if (len >= 2) {
                int first = p[0], total = p[1], n = (len - 2) / sizeof(WifiAp);
                for (int i = 0; i < n && first + i < 40; i++) memcpy(&D.aps[first + i], p + 2 + i * sizeof(WifiAp), sizeof(WifiAp));
                D.naps = total < 40 ? total : 40;
            }
            break;
        case L_CHAN:
            if (len >= 1 + (int)sizeof(ChanStats) && p[0] >= 1 && p[0] <= 14) {
                int ch = p[0];
                memcpy(&D.chan[ch], p + 1, sizeof(ChanStats));
                memmove(D.hist[ch], D.hist[ch] + 1, sizeof(uint16_t) * 59);
                D.hist[ch][59] = D.chan[ch].mgmt + D.chan[ch].data + D.chan[ch].ctrl;
            }
            break;
        case L_BLE:
            if (len >= 2) {
                int first = p[0], total = p[1], n = (len - 2) / sizeof(BleDev);
                for (int i = 0; i < n && first + i < 40; i++) memcpy(&D.ble[first + i], p + 2 + i * sizeof(BleDev), sizeof(BleDev));
                D.nble = total < 40 ? total : 40;
            }
            break;
        case L_ALERT:
            if (len >= 9) {
                memmove(&D.alerts[1], &D.alerts[0], sizeof(D.alerts[0]) * 7);
                auto &a = D.alerts[0];
                a.kind = p[0], a.ch = p[1], a.rssi = (int8_t)p[2];
                memcpy(a.bssid, p + 3, 6);
                snprintf(a.text, sizeof a.text, "%.*s", len - 9 < 47 ? len - 9 : 47, (const char *)p + 9);
                if (D.nalerts < 8) D.nalerts++;
            }
            break;
        case L_LEVEL:
            if (len >= 10) { memcpy(&D.pitch, p, 4); memcpy(&D.roll, p + 4, 4); D.level_hold = p[8]; D.level_edge = p[9]; }
            break;
        case L_IRKEY:
            if (len >= 3) {
                D.ir_brand = p[0];
                if (p[1] != 0xFF && (p[1] != D.ir_sent || len > 3)) D.ir_flash = 0.6f;
                D.ir_sent = p[1] == 0xFF ? -1 : p[1];
                D.ir_ok = p[2];
                snprintf(D.ir_brand_name, sizeof D.ir_brand_name, "%.*s", len - 3 < 23 ? len - 3 : 23, (const char *)p + 3);
            }
            break;
        case L_TEXT:
            if (len >= 1) {
                D.text_first = p[0];
                snprintf(D.text, sizeof D.text, "%.*s", len - 1 < 511 ? len - 1 : 511, (const char *)p + 1);
            }
            break;
        case L_TERM: if (term) term->feed((const char *)p, len); break;
        case L_RADIO: if (len >= (int)sizeof(RadioCmd)) radio_cmd(p[0], p[1], p[2]); break;
        case L_LAUNCH: if (len >= 1) switch_to(p[0]); break;
#ifdef CYD_S3
        case L_BAUD:   // a faster link: say yes at this speed, then move (back to 2 Mbaud if the Cardputer goes quiet)
            if (len >= 4) {
                uint32_t b = rd32(p);
                if (b >= LINK_BAUD && b <= 5000000) {
                    uint8_t m[4] = {(uint8_t)b, (uint8_t)(b >> 8), (uint8_t)(b >> 16), (uint8_t)(b >> 24)};
                    send(L_BAUD_OK, m, 4);
                    Serial.flush();
                    Serial.updateBaudRate(b);
                    linkBaud = g_cyd_baud = b;
                }
            }
            break;
#endif
        case L_HOMEAPPS:
            if (len >= 2) {
                HomeList &l = home_list();
                int total = p[0] > HOME_MAX ? HOME_MAX : p[0], first = p[1];
                int n = (len - 2) / (int)sizeof(HomeApp);
                for (int i = 0; i < n && first + i < HOME_MAX; i++) memcpy(&l.a[first + i], p + 2 + i * sizeof(HomeApp), sizeof(HomeApp));
                l.n = total;
                if (first + n >= total) {   // the whole list is in: icons for it get made; the carousel sits on the choice
                    l.gen++;
                    homeListIn = true;
                    homeAnim.pos = (float)(D.page.sel < l.n ? D.page.sel : 0);
                }
            }
            break;
        case L_INSTALL: if (len >= (int)sizeof(InstallMsg)) { memcpy(&instMsg, p, sizeof instMsg); instMsg.name[sizeof instMsg.name - 1] = instMsg.err[sizeof instMsg.err - 1] = 0; } break;
        case L_ALONE: snprintf(aloneApp, sizeof aloneApp, "%.*s", len < 40 ? len : 40, (const char *)p); aloneAt = millis(); break;
        case L_SYS: sys_receive(g_sysb, CHIP_CP, p, len); break;
        default: break;
    }
}

#ifdef CYD_C5
// the test console's "status": what this side holds of the Cardputer's last L_STATUS
void c5_dump_status()
{
    printf("status have %d epoch %u battery %d wifi %d ssid '%s' wx %d %d '%s' bright %d size %u\n", haveStatus, (unsigned)S.epoch, S.battery, S.wifi,
           S.ssid, S.wx.state, S.wx.t10, S.wx.city, S.brightness_cyd, (unsigned)sizeof(Status));
}
#endif

static void pollLink()
{
    static link_parser_t ps;
    static uint8_t rx[1024];
    // in big reads (byte by byte, Arduino's locking costs more than the link's 5 Mbaud leaves)
    int budget = 32768;   // (a steady stream never holds the frame up for long)
    for (int got; budget > 0 && (got = Serial.available()) > 0; budget -= got) {
        got = (int)Serial.read(rx, got < (int)sizeof rx ? got : (int)sizeof rx);
        if (got <= 0) break;
        g_cyd_rx += got;
        for (int i = 0; i < got; i++) {
        uint8_t type;
        const uint8_t *p;
        int len;
        uint8_t c = rx[i];
        tdk_home_feed(c);   // only acts if this copy isn't the factory one (Home in the "sd" slot)
        if (link_feed(&ps, c, &type, &p, &len)) {
#ifdef CYD_S3
            if (g_cyd_frames_in == 0) {   // the first frame over the wire: remember the way round
                prefs.begin("cyds3", false);
                if (prefs.getBool("swap", false) != s3_swapped) prefs.putBool("swap", s3_swapped);
                prefs.end();
            }
#endif
#ifdef CYD_C5
            if (g_cyd_frames_in == 0 && !usb_link_active()) {   // the first frame over the wire: remember the way round
                bool sw = Serial.rxPin() == 11;
                prefs.begin("c5link", false);
                if ((prefs.getUInt("swap", 0) != 0) != sw) prefs.putUInt("swap", sw ? 1 : 0);
                prefs.end();
            }
#endif
            g_cyd_frames_in++;
            onMessage(type, p, len);
        }
        }
    }
    g_cyd_link_errors = ps.errors;
}

// ---------------------------------------------------------------- touch: what a tap means on each page
static void onTap(int x, int y)
{
    uint8_t pg = D.page.page;
    // the header's back chevron (every page but home)
    if (pg == P_MORE && y < MORE_BACK_H && x < MORE_BACK_W) { touchMsg(TA_BACK, 0); return; }   // "< Home" and the title
    if (pg != P_HOME && pg != P_MORE && pg != P_LAUNCH && y < 44 && x < 60) {
        if (pg == P_IR && x > 24) {} else { touchMsg(TA_BACK, 0); return; }
    }
    switch (pg) {
        case P_HOME: case P_MORE: {
            if (y > DOCK_Y - 18) {
                int i = dock_index_at(x, homeAnim.pos);
                if (i >= 0) touchMsg(i == D.page.sel ? TA_OK : TA_SELECT, (uint8_t)i);
            } else if (y > 80 && y < 190) touchMsg(TA_OK, D.page.sel);   // the big tile or its name
            break;
        }
        case P_MENU: {
            const int Y0 = 56, RH = 29, ROWS = 6;
            int top = D.menu.sel - 1 > 0 ? D.menu.sel - 1 : 0;
            if (top > D.menu.n - ROWS) top = D.menu.n - ROWS > 0 ? D.menu.n - ROWS : 0;
            int r = (y - Y0) / RH;
            if (y >= Y0 && r < ROWS && top + r < D.menu.n) {
                int i = top + r;
                // a tap on the right part of a row with a value steps it
                if (D.menu.items[i].value[0] && x > 250 && D.menu.items[i].value[0] != '\x01' && D.menu.items[i].value[0] != '\x02') touchMsg(TA_RIGHT, (uint8_t)i);
                else touchMsg(TA_OK, (uint8_t)i);
                if (!(D.menu.items[i].flags & (MI_HEADER | MI_DISABLED))) D.menu.sel = (uint8_t)i;
            }
            break;
        }
        case P_FILES: {
            int top = files_cyd_top(D.menu), r = (y - FILES_Y0) / FILES_RH;
            if (y >= FILES_Y0 && r < FILES_ROWS && top + r < D.menu.n) { D.menu.sel = (uint8_t)(top + r); touchMsg(TA_OK, (uint8_t)(top + r)); }
            break;
        }
        case P_FVIEW: case P_TEXT:   // the top half pages back, the bottom half on
            if (y >= 44) touchMsg(TA_SCROLL, (uint8_t)(y < 142 ? 128 - 12 : 128 + 12));
            break;
        case P_IR:
            if (y < 44) touchMsg(x < 180 ? TA_LEFT : TA_RIGHT, 0);
            for (int i = 0; i < IR_NPAD; i++) {
                const IrBtn &b = IR_PAD[i];
                if (x >= b.x && x < b.x + b.w && y >= b.y && y < b.y + b.h) { touchMsg(TA_BUTTON, (uint8_t)b.id); break; }
            }
            break;
        case P_WIFI_SCAN: case P_BLE: {
            const int Y0 = pg == P_BLE ? 52 : 52, RH = pg == P_BLE ? 23 : 26;
            int top = pg == P_BLE ? (D.page.sel > 6 ? D.page.sel - 6 : 0) : (D.page.sel > 5 ? D.page.sel - 5 : 0);
            if (pg == P_BLE && x < 184) break;
            int r = (y - Y0) / RH;
            if (y >= Y0 && r >= 0) touchMsg(TA_OK, (uint8_t)(top + r));
            break;
        }
        case P_SYSMON:
            // the tab strip
            if (y >= 48 && y < 72) {
                int i = (x - (160 - SYS_TABS * 25)) / 50;
                if (i >= 0 && i < SYS_TABS) touchMsg(TA_SELECT, (uint8_t)i);
            } else if (y >= 72) touchMsg(TA_OK, 0);
            break;
        default: touchMsg(TA_OK, 0); break;
    }
}

// A finger on the glass: a tap, or a drag. A drag is decided by its first 12 px of travel:
//   across   home: the carousel follows the finger, and lands on the nearest app
//            System: the next or previous tab; elsewhere: to the right goes back
//   up/down  lists (menus, Files, networks, devices): the pick moves a row every row's height;
//            a page of text scrolls a line every line's height
// What moves here moves at once (the Cardputer's answer follows).
static bool homeDrag;   // the carousel is under the finger (homeAnim.pos isn't eased meanwhile)

static int listRowH(uint8_t pg)
{
    switch (pg) {
        case P_MENU: return 29;
        case P_FILES: return FILES_RH;
        case P_WIFI_SCAN: return 26;
        case P_BLE: case P_BT_CLASSIC: return 23;
        default: return 0;
    }
}
// move a list's pick by d rows (skipping headers), here and on the Cardputer
static void listStep(uint8_t pg, int d)
{
    if (pg == P_MENU || pg == P_FILES) {
        int i = D.menu.sel, n = D.menu.n;
        if (n <= 0) return;
        int k = i;
        do { k += d > 0 ? 1 : -1; } while (k >= 0 && k < n && (D.menu.items[k].flags & MI_HEADER));
        if (k < 0 || k >= n) return;
        D.menu.sel = (uint8_t)k;
        touchMsg(TA_SELECT, (uint8_t)k);
    } else {
        int n = pg == P_WIFI_SCAN ? D.naps : D.nble;
        int k = D.page.sel + (d > 0 ? 1 : -1);
        if (k < 0 || k >= n) return;
        D.page.sel = (uint8_t)k;
        touchMsg(TA_SELECT, (uint8_t)k);
    }
}

static void pollTouch()
{
    static bool down = false;
    static int sx, sy, lx, ly, mode;   // mode: 0 not yet a drag, 1 across, 2 up/down
    static float acc, homeStart;
    static uint32_t t0;
    int x, y;
    bool d = touchXY(&x, &y);
    uint8_t pg = D.page.page;
    if (d && !down) { sx = lx = x, sy = ly = y, t0 = millis(), mode = 0, acc = 0, homeStart = homeAnim.pos; }
#ifdef CYD_S3
    if (d && !down) USBSerial.printf("T down %d %d\n", x, y);
    if (!d && down) USBSerial.printf("T up %d %d (moved %d, %d)\n", lx, ly, lx - sx, ly - sy);
#endif
    if (d && down) {
        int dx = x - sx, dy = y - sy;
        if (mode == 0 && (abs(dx) > 12 || abs(dy) > 12)) mode = abs(dx) > abs(dy) ? 1 : 2;
        if (mode == 1 && (pg == P_HOME || pg == P_MORE)) {   // the carousel under the finger
            homeDrag = true;
            float p = homeStart - dx / 72.0f;
            homeAnim.pos = p < -0.3f ? -0.3f : p > home_list().n - 0.7f ? home_list().n - 0.7f : p;
        } else if (mode == 2) {
            int rh = listRowH(pg);
            acc += (float)(ly - y);   // finger up: further down the list
            if (rh) {
                while (acc >= rh) { acc -= rh; listStep(pg, 1); }
                while (acc <= -rh) { acc += rh; listStep(pg, -1); }
            } else if (pg == P_FVIEW || pg == P_TEXT) {
                int lines = (int)(acc / 13);
                if (lines) { acc -= lines * 13; touchMsg(TA_SCROLL, (uint8_t)(128 + (lines > 100 ? 100 : lines < -100 ? -100 : lines))); }
            }
        }
        lx = x, ly = y;
    }
    if (!d && down) {
        int dx = lx - sx;
        if (mode == 0 && millis() - t0 < 700) onTap(sx, sy);
        else if (mode == 1) {
            if (pg == P_HOME || pg == P_MORE) {
                int i = (int)lroundf(homeAnim.pos);
                if (abs(dx) > 30 && i == D.page.sel) i += dx < 0 ? 1 : -1;   // a flick moves at least one
                i = i < 0 ? 0 : i >= home_list().n ? home_list().n - 1 : i;
                D.page.sel = (uint8_t)i;
                touchMsg(TA_SELECT, (uint8_t)i);
            } else if (pg == P_SYSMON && abs(dx) > 50) {
                int t = D.page.sel + (dx < 0 ? 1 : -1);
                if (t >= 0 && t < SYS_TABS) { D.page.sel = (uint8_t)t; touchMsg(TA_SELECT, (uint8_t)t); }
            } else if (pg == P_IR && abs(dx) > 50) touchMsg(dx < 0 ? TA_RIGHT : TA_LEFT, 0);
            else if (dx > 80 && pg != P_LAUNCH && pg != P_SAVER) touchMsg(TA_BACK, 0);   // to the right: back
        }
        homeDrag = false;
    }
    down = d;
}

// ---------------------------------------------------------------- drawing
static void draw(Gfx &g)
{
    uint8_t pg = D.page.page;
    int icon = -1;
    uint16_t acc = th::ACCENTS[S.accent % 6];
    switch (pg) {
        case P_HOME: case P_MORE: cyd_draw_home(g, S, D.page.sel < home_list().n ? D.page.sel : 0, homeAnim, pg == P_MORE); break;
        case P_LAUNCH: cyd_draw_launch(g, launchApp, launchT); break;
        case P_INSTALL: draw_install(g); break;
        case P_MENU: {
            // the menu's tool: guess it from the title so its colour and icon show
            for (int i = 0; i < A_COUNT; i++) if (!strncmp(D.menu.title, APPS[i].name, strlen(APPS[i].name))) { icon = APPS[i].icon; acc = APPS[i].accent; }
            if (icon < 0 && filesCtx) { icon = I_FOLDER; acc = APPS[A_FILES].accent; }
            if (icon < 0) icon = I_GEAR;
            cyd_draw_menu(g, S, D.menu, D.menu_hl, acc, icon, D.t);
            break;
        }
        case P_WIFI_SCAN: cyd_draw_aps(g, S, D, APPS[A_WIFI].accent); break;
        case P_WIFI_CHAN: cyd_draw_channels(g, S, D, APPS[A_WIFI].accent); break;
        case P_WIFI_MON: cyd_draw_monitor(g, S, D, APPS[A_WIFI].accent); break;
        case P_WIFI_ALERT: cyd_draw_alerts(g, S, D, APPS[A_WIFI].accent); break;
        case P_BLE: case P_BT_CLASSIC: cyd_draw_ble(g, S, D, APPS[A_BLE].accent); break;
        case P_BLE_FIND: cyd_draw_finder(g, S, D, APPS[A_BLE].accent); break;
        case P_IR: cyd_draw_ir(g, S, D, APPS[A_IR].accent); break;
        case P_LEVEL: cyd_draw_level(g, S, D, APPS[A_LEVEL].accent); break;
        case P_SAVER: { int dx, dy; burn_shift(millis() / 60000, &dx, &dy); cyd_draw_saver(g, S, dx, dy); break; }
        case P_SYSMON: cyd_draw_sys(g, S, g_sysb, D.page.sel, APPS[A_SYSMON].accent); break;
        case P_FILES: cyd_draw_files(g, S, D.menu, D.menu_hl, APPS[A_FILES].accent, D.page.title, {D.page.sub | D.page.flags << 8, D.page.arg}); break;
        case P_FVIEW: cyd_draw_fview(g, S, D.text, APPS[A_FILES].accent, D.page.sub == 1, D.page.arg); break;
        case P_TEXT:
            if (filesCtx) acc = APPS[A_FILES].accent;
            if (D.text[0] == '#') cyd_draw_text(g, S, D, acc, filesCtx ? I_FOLDER : I_GEAR);
            else cyd_draw_input(g, S, D, acc);
            break;
        case P_SSH: {
            acc = APPS[A_SSH].accent;
            g.fill(0, 0, 320, 240, 0);
            g.fill(0, 0, 320, 16, th::CARD);
            g.text(6, 8, D.page.title[0] ? D.page.title : "SSH", th::f_small(), acc, lgfx::middle_left);
            char hm[8];
            fmt_clock(S, hm, sizeof hm, nullptr, 0);
            g.text(314, 8, hm, th::f_small(), th::DIM, lgfx::middle_right);
            if (!term) break;
            static uint16_t row[320 * 8];
            const TermFont &f = f5x8;
            for (int r = 0; r < term->rows; r++) {
                int y = 18 + r * f.h;
                if (!g.rows(y, f.h)) continue;
                vt::draw_row(*term, r, f, pal, row, 320, 0, term->cols, (r == term->y && term->cursor_on && fmodf(D.t, 1) < 0.6f) ? term->x : -1, true);
                g.image(0, y, 320, f.h, row);
            }
            break;
        }
        default: g.fill(0, 0, 320, 240, th::BG); break;
    }
    cyd_draw_toast(g, D);
}

static void waiting()
{
    static float t = 0;
    t += 0.05f;
#ifdef CYD_FRAMES
    static uint32_t drawUs, n, since;
    uint32_t t0 = micros();
    if (s3_stress) screen.invalidate();
#endif
    screen.render([&](Gfx &g) {
        cyd_background(g, th::ACCENTS[0], t, 160, 100);
        int dx, dy;
        burn_shift(millis() / 60000, &dx, &dy);
        if (aloneApp[0]) {   // an app with no half for this screen is running below
            g.text(160 + dx, 92 + dy, aloneApp, th::f_title(), th::TEXT, lgfx::middle_center);
            g.text(160 + dx, 124 + dy, "runs on Core 1: it has nothing", th::f_body(), th::DIM, lgfx::middle_center);
            g.text(160 + dx, 142 + dy, "to show on this screen yet", th::f_body(), th::DIM, lgfx::middle_center);
        } else {
            g.text(160 + dx, 96 + dy, "microDeck", th::f_huge(), th::TEXT, lgfx::middle_center);
            g.text(160 + dx, 136 + dy, "waiting for Core 1...", th::f_body(), th::DIM, lgfx::middle_center);
        }
#ifdef CYD_S3
        char b[72];
        snprintf(b, sizeof b, "link: RX IO%d, TX IO%d, %u bytes in", s3_swapped ? CYD_LINK_A : CYD_LINK_B, s3_swapped ? CYD_LINK_B : CYD_LINK_A,
                 (unsigned)g_cyd_rx);
        g.text(160, 222, b, th::f_small(), th::FAINT, lgfx::middle_center);
        // upside down? a button to turn the picture round (kept in NVS)
        g.sround(110, 166, 100, 30, 15, th::c565(44, 44, 48));
        g.text(160, 181, "Rotate", th::f_body(), th::TEXT, lgfx::middle_center);
        if (s3_touch_x >= 0) g.scircle(s3_touch_x, s3_touch_y, 7, th::ACCENTS[0]);   // the touch test: under the finger?
        g.text(160, 206, "hold anywhere 2 s: tune the panel", th::f_small(), th::FAINT, lgfx::middle_center);
#endif
#ifdef CYD_C5
        char b[64];
        snprintf(b, sizeof b, "link: RX IO%d, TX IO%d%s, %u bytes in", Serial.rxPin(), Serial.txPin(), Serial.rxPin() == 11 ? " (swapped)" : "",
                 (unsigned)Serial.rxBytes());
        g.text(160, 222, b, th::f_small(), th::FAINT, lgfx::middle_center);
#endif
    }, 0, 240, false);
#ifdef CYD_FRAMES
    drawUs += micros() - t0, n++;
    if (millis() - since > 5000) {   // the frame timing on USB (no Cardputer needed)
        char b[128];
        int k = snprintf(b, sizeof b, "frames (waiting%s): %u us a frame, last send %u rows in %u us\n", s3_stress ? ", all resent" : "",
                         (unsigned)(drawUs / (n ? n : 1)), (unsigned)pushRows, (unsigned)pushUs);
        USBSerial.write((const uint8_t *)b, k);
        drawUs = n = 0, since = millis();
    }
#endif
}

void setup()
{
    setCpuFrequencyMhz(240);
#ifdef CYD_S3
    // an app's half comes at 5 Mbaud with up to SD_WINDOW (32 KB) on its way: room for all of it while a
    // frame is drawn and sent
    Serial.setRxBufferSize(36864);
#else
    Serial.setRxBufferSize(8192);
#endif
#ifdef CYD_S3
    prefs.begin("cyds3", true);
    s3_swapped = prefs.getBool("swap", false);
    prefs.end();
    Serial.begin(LINK_BAUD, SERIAL_8N1, s3_swapped ? CYD_LINK_A : CYD_LINK_B, s3_swapped ? CYD_LINK_B : CYD_LINK_A);
    // the RX FIFO (128 bytes) emptied at 64, not the driver's 120: at 5 Mbaud 120 leaves the interrupt 16 us
    Serial.setRxFIFOFull(64);
#else
    Serial.begin(LINK_BAUD);
#endif
    touch_begin();
#ifdef CYD_S3
    USBSerial.setTxTimeoutMs(0);   // nobody listening: don't wait
    USBSerial.begin(115200);
    s3_shot = (uint16_t *)heap_caps_calloc(CYD_W * CYD_H, 2, MALLOC_CAP_SPIRAM);
    gfx_push_hook() = s3_shot_hook;
#endif
    tft.init();
#ifdef CYD_S3
    s3_rotate();   // (the refresh in the panel's row order from the start: see lgfx_cyd_s3.h)
#else
    tft.setRotation(CYD_ROTATION);
#endif
    tft.setBrightness(180);
    pickDisplaySpeed();
#ifdef CYD_S3
    prefs.begin("cyds3", true);
    s3_vcom = prefs.getUChar("vcom", 0xBD);
    prefs.end();
    if (s3_vcom != 0xBD) s3_send_vcom(s3_vcom);
#endif
    g_display_hz = displayHz;
    sys_cyd_start();
#if defined(CYD_FRAMES)
    if (!framesBegin()) { screen.begin_double(&tft); tft.startWrite(); }   // no PSRAM: strips, one core
#elif defined(CYD_DOUBLE_FRAME)
    screen.begin_double(&tft);
    tft.startWrite();   // the bus stays ours: frames go out by DMA while the next is drawn
#else
    screen.begin(&tft);
#endif
    pal.init(0xd8d8d8, 0x000000, 0x9a7cff);
    memset(&S, 0, sizeof S);
    home_list_tools();   // until the Cardputer sends the whole list
    S.cp.temp_c10 = S.cyd.temp_c10 = -1000;
    S.battery = -1;
}

void loop()
{
#ifdef CYD_S3
    s3_usb_poll();
#endif
    static uint32_t lastFrame = millis(), lastReq = 0, lastStat = 0, frames = 0, busyUs = 0;
    pollLink();
    sdFlashStep();
    uint32_t now = millis();
    if (linkBaud != LINK_BAUD && now - lastHeard > 3000) { Serial.updateBaudRate(LINK_BAUD); linkBaud = g_cyd_baud = LINK_BAUD; }   // the Cardputer went quiet: as at the start
    // (the home screen waits for its list: drawn before, it would show apps that aren't there, then jump)
    if (!haveStatus || now - lastHeard > 4000 || ((D.page.page == P_HOME || D.page.page == P_MORE) && !homeListIn)) {
        if (now - lastReq > 500) { lastReq = now; send(L_REQ, nullptr, 0); }
#ifdef CYD_C5
        // The UART connector's two data pins, either way round: RXD = IO12 / TXD = IO11 as labelled (the
        // Cardputer's G3 on RXD, G4 on TXD), or swapped (G3 on TXD, G4 on RXD). Until frames come in, try
        // one, then the other; once they do, keep it (NVS "c5link"/"swap") so it starts right next time.
        static int swapped = -1;
        static uint32_t pinsAt;
        if (swapped < 0) {
            prefs.begin("c5link", true);
            swapped = prefs.getUInt("swap", 0) ? 1 : 0;
            prefs.end();
            Serial.setPins(swapped ? 11 : 12, swapped ? 12 : 11);
            pinsAt = now;
        }
        if (g_cyd_frames_in == 0 && now - pinsAt > 1500) {
            swapped ^= 1;
            Serial.setPins(swapped ? 11 : 12, swapped ? 12 : 11);
            pinsAt = now;
        }
#endif
#ifdef CYD_S3
        static uint32_t pinsAt;
        if (!pinsAt) pinsAt = now;
        if (g_cyd_frames_in == 0 && now - pinsAt > 1500) { s3_link_pins(!s3_swapped); pinsAt = now; }
        {
            static bool was;
            int tx, ty;
            bool dn = touchXY(&tx, &ty);
            s3_touch_x = dn ? tx : -1, s3_touch_y = dn ? ty : -1;
            static uint32_t downAt;
            if (dn && !was) downAt = now;
            if (dn && !was && tx >= 110 && tx < 210 && ty >= 160 && ty < 202) { s3_set_rot180(!s3_rot180); screen.invalidate(); }
            else if (dn && was && now - downAt > 2000 && !(tx >= 110 && tx < 210 && ty >= 160 && ty < 202)) { s3_tune(); downAt = now + 600000; }
            was = dn;
        }
#endif
        {
            static uint32_t waitSince;
            if (!waitSince || now - lastHeard < 4000 && haveStatus) waitSince = now | 1;
            tft.setBrightness(now - waitSince > 60000 ? CYD_BACKLIGHT(10) : 180);
        }
        waiting();
#ifdef CYD_DOUBLE_FRAME
        for (int k = 0; k < 4 && cyd_home_prewarm_step(); k++) {}   // the home masks, before the Cardputer is there
#endif
        delay(30);
        return;
    }
    pollTouch();
    radio_poll();
    float dt = (now - lastFrame) / 1000.0f;
    lastFrame = now;
    if (dt > 0.1f) dt = 0.1f;
    D.t += dt;
    homeAnim.t += dt;
    if (!homeDrag) homeAnim.pos = th::approach(homeAnim.pos, (float)D.page.sel, 12, dt);
    D.menu_hl = th::approach(D.menu_hl, (float)D.menu.sel, 20, dt);
    if (D.toast_t > 0) D.toast_t -= dt;
    if (D.ir_flash > 0) D.ir_flash -= dt;
    launchT += dt;
    installTick(dt);
    // the screensaver's clock: drawn again only when the minute, the battery or a toast changes
    static uint32_t saverSig;
    static bool saverDrawn, saverToast;
    bool saver = D.page.page == P_SAVER, skip = false;
    if (saver) {
        uint32_t sig = saver::signature(S);
        skip = saverDrawn && sig == saverSig && D.toast_t <= 0 && !saverToast;
        saverSig = sig;
        saverToast = D.toast_t > 0;
    }
    saverDrawn = saver;
    uint32_t t0 = micros();
    if (!skip) screen.render(draw, 0, 240, false);
    uint32_t took = micros() - t0;
    busyUs += took;
    g_cyd_ui_busy_us += took;
    g_cyd_ui_frames++;
    frames++;
    sys_cyd_tick(D.page.page == P_SYSMON);
    // our vital signs, once a second
    if (now - lastStat >= 1000) {
        ChipInfo ci = {};
        uint32_t el = now - lastStat;
        int busy = (int)(busyUs / 10 / (el ? el : 1));
        ci.cpu[1] = (uint8_t)(busy > 100 ? 100 : busy);
        ci.cpu[0] = 0;
        ci.heap = ESP.getFreeHeap();
        ci.heap_min = ESP.getMinFreeHeap();
        ci.temp_c10 = (int16_t)(temperatureRead() * 10);
        ci.uptime_s = now / 1000;
        ci.fps = (uint16_t)(frames * 1000 / (el ? el : 1));
        S.cyd = ci;
        send(L_YSTAT, &ci, sizeof ci);
#ifdef CYD_FRAMES
        static int logN;
        if (++logN % 5 == 0) {   // how the frames go (USB, for a PC that listens)
            char b[128];
            int n = snprintf(b, sizeof b, "frames: %u fps, drawing %u%% of core 1, last send %u rows in %u us\n", (unsigned)ci.fps, (unsigned)ci.cpu[1],
                             (unsigned)pushRows, (unsigned)pushUs);
            USBSerial.write((const uint8_t *)b, n);
        }
#endif
        static CydChip chip;
        if (!chip.sd_slot) {
            const esp_partition_t *sp = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, "sd");
            if (!sp) sp = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, "app0");   // a CYD-S3: its cache slots
#ifdef CYD_C5
            chip.kind = CYDK_C5;
#elif defined(CYD_S3)
            chip.kind = CYDK_S3;
#else
            chip.kind = CYDK_ESP32;
#endif
            chip.cores = (uint8_t)portNUM_PROCESSORS;
            chip.psram_mb = (uint16_t)(ESP.getPsramSize() >> 20);
            chip.sd_slot = sp ? sp->size : 1;
        }
        send(L_YCHIP, &chip, sizeof chip);
        lastStat = now;
        frames = 0;
        busyUs = 0;
    }
    // smooth while things move, gentle otherwise (the home background drifts slowly)
    bool moving = fabsf(homeAnim.pos - D.page.sel) > 0.01f || fabsf(D.menu_hl - D.menu.sel) > 0.01f || D.toast_t > 0 || D.ir_flash > 0 ||
                  D.page.page == P_LAUNCH || D.page.page == P_INSTALL || D.page.page == P_BLE || D.page.page == P_LEVEL || D.page.page == P_TEXT || D.page.page == P_SSH;
    // idle on the home screen: get the icons the next move will need ready now
#ifdef CYD_DOUBLE_FRAME
    if (!moving) cyd_home_prewarm_step();   // every home mask, a few a frame while nothing moves
#endif
    if (!moving && (D.page.page == P_HOME || D.page.page == P_MORE) && D.page.sel < home_list().n) cyd_home_prewarm(D.page.sel);
    delay(moving ? 1 : 25);
}
