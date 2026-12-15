// Apps on the SD card: every app but Home's own tools, since 2026-12-11 Flight, Groove and SnakeByte too.
// Each is a folder in /sd/tinydeck/apps:
//     info.txt        name=..., tagline=..., icon=... (map, note, book, chat, game, plane, ...), accent=#rrggbb
//     cardputer.bin   the Cardputer's app image
//     cyd.bin         the classic CYD's half (optional); cyd-s3.bin the CYD-S3's, cyd-c5.bin the CYD-C5's
// They show on the home screen with the tools. The one picked is copied into a slot of the Cardputer
// ("maps" and "notes" keep those two; "sd" the rest) and its CYD half into the CYD (a CYD-S3 keeps the
// three it ran last as well), then both restart into it. Each slot remembers what it holds, so an app
// that's already there starts at once.
//
// And from the PC: tools/push.py sends files over USB straight onto the card (no need to take it out).
#include <memory>
#include <new>
#include "app.h"
#include "menu.h"
#include "sdcard.h"
#include "esp_ota_ops.h"
#include "esp_partition.h"
#include "esp_system.h"
#include "esp_log.h"
#include "esp_rom_crc.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_image_format.h"
#include "view_install.h"
#include "nvs.h"
#include "driver/usb_serial_jtag.h"
#include "driver/usb_serial_jtag_vfs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/queue.h"
#include <dirent.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <string>
#include <vector>
#include <algorithm>

static const char *TAG = "sdapps";
static const char *ROOT = "/sd/tinydeck/apps";

namespace sdapps {

struct App { std::string dir, name, tagline; long cp_size = 0, cyd_size = 0; uint8_t icon = I_SD; uint16_t accent = 0; };
static std::vector<App> s_apps;   // the card's apps, as the home screen lists them
static QueueHandle_t s_ack;
static volatile int s_usb_files;   // files received from the PC since the last look

struct Ack { uint8_t status; uint32_t off; };
void from_cyd(const lnk::In &m)
{
    if (m.type != L_SD_ACK || m.len < 5) return;
    Ack a = {m.data[0], (uint32_t)m.data[1] | m.data[2] << 8 | m.data[3] << 16 | (uint32_t)m.data[4] << 24};
    if (s_ack) xQueueSend(s_ack, &a, 0);
}

static inline int ms_now() { return (int)(esp_timer_get_time() / 1000); }

static long file_size(const std::string &p)
{
    struct stat st;
    return stat(p.c_str(), &st) == 0 ? (long)st.st_size : -1;
}

static void scan(std::vector<App> &out)
{
    out.clear();
    if (!sdcard::mounted()) return;
    DIR *d = opendir(ROOT);
    if (!d) return;
    while (struct dirent *e = readdir(d)) {
        if (e->d_name[0] == '.') continue;
        App a;
        a.dir = e->d_name;
        std::string base = std::string(ROOT) + "/" + a.dir;
        a.cp_size = file_size(base + "/cardputer.bin");
        if (a.cp_size <= 0) continue;
        a.cyd_size = file_size(base + "/cyd.bin");
        a.name = a.dir;
        FILE *f = fopen((base + "/info.txt").c_str(), "r");
        if (f) {
            char ln[200];
            while (fgets(ln, sizeof ln, f)) {
                std::string s = ln;
                while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
                if (!s.compare(0, 5, "name=")) a.name = s.substr(5);
                else if (!s.compare(0, 8, "tagline=")) a.tagline = s.substr(8);
                else if (!s.compare(0, 5, "icon=")) { uint8_t ic = icon_named(s.c_str() + 5); if (ic != 0xFF) a.icon = ic, a.accent = a.accent ? a.accent : 1; }
                else if (!s.compare(0, 8, "accent=") && s.size() >= 14) {
                    unsigned v = (unsigned)strtoul(s.c_str() + 8 + (s[8] == '#'), nullptr, 16);
                    a.accent = th::c565((v >> 16) & 255, (v >> 8) & 255, v & 255);
                }
            }
            fclose(f);
        }
        // the known apps' look, where info.txt doesn't give one
        if (const KnownApp *k = known_app(a.dir.c_str())) {
            if (a.icon == I_SD) a.icon = k->icon;
            if (a.accent <= 1) a.accent = k->accent;
        }
        if (a.accent <= 1) {   // a colour of its own, from its name
            static const uint16_t C[] = {th::c565(10, 132, 255), th::c565(255, 159, 10), th::c565(48, 209, 88), th::c565(191, 90, 242),
                                         th::c565(255, 55, 95), th::c565(100, 210, 255), th::c565(255, 204, 0)};
            uint32_t h = 0;
            for (char c : a.dir) h = h * 31 + (uint8_t)c;
            a.accent = C[h % 7];
        }
        out.push_back(a);
    }
    closedir(d);
    auto rank = [](const App &a) { return !strcasecmp(a.dir.c_str(), "Maps") ? 0 : !strcasecmp(a.dir.c_str(), "Notes") ? 1 : 2; };
    std::sort(out.begin(), out.end(), [&](const App &x, const App &y) {
        if (rank(x) != rank(y)) return rank(x) < rank(y);
        return strcasecmp(x.name.c_str(), y.name.c_str()) < 0;
    });
}

// the Cardputer's slot for an app: Maps and Notes have their own, the rest share "sd"
static const char *slot_for(const std::string &dir)
{
    if (!strcasecmp(dir.c_str(), "Maps")) return "maps";
    if (!strcasecmp(dir.c_str(), "Notes")) return "notes";
    return "sd";
}
static const esp_partition_t *part_for(const std::string &dir)
{
    const esp_partition_t *p = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, slot_for(dir));
    return p ? p : esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, "sd");
}

// what the slot holds: size and id (image_id) of the image last written there
struct Held { uint32_t size, crc; char dir[32]; };
static std::string held_key(const esp_partition_t *p) { return std::string("cp_") + p->label; }   // a key per slot
static bool held(const esp_partition_t *p, Held *h)
{
    nvs_handle_t n;
    if (nvs_open("sdapps", NVS_READONLY, &n) != ESP_OK) return false;
    size_t len = sizeof *h;
    bool ok = nvs_get_blob(n, held_key(p).c_str(), h, &len) == ESP_OK && len == sizeof *h;
    nvs_close(n);
    return ok;
}
// Flash is written between two frames, never in the middle of one (writing it stops the screen too): this
// waits for the frame being drawn and holds the next one back while it lives.
struct FrameHold {
    FrameHold() { ui_flash_hold(true); }
    ~FrameHold() { ui_flash_hold(false); }
};
// A block is written in pieces with a frame drawn between them (the screen can't draw while flash is written):
// the check and the erase, then its halves. ~0.1 s each: the install screen keeps moving, at little cost.
constexpr uint32_t WRITE_PIECE = 32768;
static void set_held(const esp_partition_t *p, const Held *h)   // null: it holds nothing known (being written)
{
    FrameHold hold;
    nvs_handle_t n;
    if (nvs_open("sdapps", NVS_READWRITE, &n) != ESP_OK) return;
    if (h) nvs_set_blob(n, held_key(p).c_str(), h, sizeof *h);
    else nvs_erase_key(n, held_key(p).c_str());
    nvs_commit(n);
    nvs_close(n);
}
static bool file_crc(const std::string &p, uint32_t *size, uint32_t *crc)
{
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) return false;
    std::unique_ptr<uint8_t[]> bp(new (std::nothrow) uint8_t[4096]);   // (only while it runs)
    uint8_t *buf = bp.get();
    if (!buf) { fclose(f); return false; }
    uint32_t c = 0, n = 0;
    size_t got;
    while ((got = fread(buf, 1, 4096, f)) > 0) { c = esp_rom_crc32_le(c, buf, got); n += got; }
    fclose(f);
    *size = n;
    *crc = c;
    return true;
}
// What tells two images apart, without reading them through: an app image ends with the SHA-256 of all
// that comes before it (header byte 23 says so), so its CRC is the id. Images without one: the whole file's.
static bool image_id(const std::string &p, uint32_t *size, uint32_t *id)
{
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) return false;
    uint8_t h[24], tail[32];
    bool ok = fread(h, 1, 24, f) == 24 && h[0] == 0xE9 && h[23] == 1 && fseek(f, 0, SEEK_END) == 0;
    long n = ok ? ftell(f) : -1;
    ok = ok && n > 64 && fseek(f, n - 32, SEEK_SET) == 0 && fread(tail, 1, 32, f) == 32;
    fclose(f);
    if (!ok) return file_crc(p, size, id);
    *size = (uint32_t)n;
    *id = esp_rom_crc32_le((uint32_t)n, tail, 32);
    return true;
}

// ---------------------------------------------------------------- the copying (its own task)
// Core 2's half goes first, streamed at the link's full speed into its PSRAM; then both chips write their
// own flash at the same time. Each skips the 64 KB blocks that already hold the right bytes.
struct Job {
    App app;
    volatile int stage = IS_CHECK;
    volatile uint32_t cp_size = 0, cp_done = 0;       // this chip's image, written so far
    volatile uint32_t cyd_size = 0, cyd_in = 0, cyd_written = 0;   // Core 2's: in its memory, in its flash
    volatile int core2 = C2_WAIT;
    volatile uint32_t rate = 0;                       // bytes a second over the link, while sending
    volatile bool done = false, ok = false, cyd_side = false;
    char msg[64] = "";
};

static bool wait_ack(Ack *a, int ms) { return xQueueReceive(s_ack, a, pdMS_TO_TICKS(ms)) == pdTRUE; }

// a slot from a file: block by block, each compared first and only erased and written when it differs,
// then the image checked as the bootloader will
static bool flash_from_file(const esp_partition_t *part, const std::string &path, uint32_t size, volatile uint32_t *done, char *msg, size_t msgn)
{
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) { snprintf(msg, msgn, "can't open %s", path.c_str() + path.rfind('/') + 1); return false; }
    std::unique_ptr<uint8_t[]> bp(new (std::nothrow) uint8_t[8192]);   // (only while it runs)
    uint8_t *buf = bp.get(), *cmp = buf + 4096;
    if (!buf) { fclose(f); snprintf(msg, msgn, "not enough memory"); return false; }
    int t0 = ms_now(), skipped = 0;
    bool ok = true;
    for (uint32_t blk = 0; blk < size && ok; blk += 65536) {
        uint32_t end = std::min<uint32_t>(blk + 65536, size);
        {
            FrameHold hold;
            bool same = fseek(f, blk, SEEK_SET) == 0;
            for (uint32_t o = blk; o < end && same; o += 4096) {
                uint32_t n = std::min<uint32_t>(4096, end - o);
                same = fread(buf, 1, n, f) == n && esp_partition_read(part, o, cmp, n) == ESP_OK && !memcmp(buf, cmp, n);
            }
            if (same) { skipped++; *done = end; continue; }
            if (esp_partition_erase_range(part, blk, (end - blk + 4095) & ~4095u) != ESP_OK) { snprintf(msg, msgn, "can't erase Core 1's slot"); ok = false; break; }
        }
        fseek(f, blk, SEEK_SET);
        for (uint32_t piece = blk; piece < end && ok; piece += WRITE_PIECE) {
            FrameHold hold;
            for (uint32_t o = piece; o < std::min(piece + WRITE_PIECE, end) && ok; o += 4096) {
                uint32_t n = std::min<uint32_t>(4096, end - o);
                if (fread(buf, 1, n, f) != n) { snprintf(msg, msgn, "read error"); ok = false; }
                else if (esp_partition_write(part, o, buf, n) != ESP_OK) { snprintf(msg, msgn, "can't write Core 1's slot"); ok = false; }
                else *done = o + n;
            }
        }
    }
    fclose(f);
    if (ok) {
        esp_partition_pos_t pos = {(uint32_t)part->address, (uint32_t)part->size};
        esp_image_metadata_t md;
        if (esp_image_verify(ESP_IMAGE_VERIFY_SILENT, &pos, &md) != ESP_OK) { snprintf(msg, msgn, "the app's image didn't check out"); ok = false; }
    }
    ESP_LOGI(TAG, "cp: %u B into %s in %d ms (%d of %u blocks already there) %s", (unsigned)size, part->label, ms_now() - t0, skipped, (unsigned)((size + 65535) / 65536), ok ? "ok" : msg);
    return ok;
}

static bool copy_cardputer(Job &j, const esp_partition_t *part)
{
    std::string path = std::string(ROOT) + "/" + j.app.dir + "/cardputer.bin";
    uint32_t size, id;
    if (!image_id(path, &size, &id)) { snprintf(j.msg, sizeof j.msg, "can't read the app"); return false; }
    j.cp_size = size;
    if (size > part->size) { snprintf(j.msg, sizeof j.msg, "too big for Core 1 (%u KB)", (unsigned)(part->size / 1024)); return false; }
    Held h;
    uint8_t magic = 0;
    esp_partition_read(part, 0, &magic, 1);
    if (held(part, &h) && h.size == size && h.crc == id && magic == 0xE9) { ESP_LOGI(TAG, "cp: already in %s", part->label); j.cp_done = size; return true; }
    set_held(part, nullptr);   // half written, it holds nothing anyone should start
    if (!flash_from_file(part, path, size, &j.cp_done, j.msg, sizeof j.msg)) return false;
    Held nh = {size, id, {0}};
    strncpy(nh.dir, j.app.dir.c_str(), sizeof nh.dir - 1);
    set_held(part, &nh);
    return true;
}

// Core 2's half, streamed: the whole image at the link's speed, at most SD_WINDOW ahead of what it has
// said it holds. A gap (it says SD_RESYNC) or a silence goes back to the last good place.
static bool stream_cyd(Job &j, FILE *f, uint32_t size, char *msg, size_t msgn)
{
    static uint8_t pkt[LINK_MAX];
    const int CH = LINK_MAX - 4;
    std::unique_ptr<uint8_t[]> bp(new (std::nothrow) uint8_t[8192]);
    uint8_t *buf = bp.get();
    if (!buf) { snprintf(msg, msgn, "not enough memory"); return false; }
    uint32_t bstart = 0, blen = 0, next = 0, acked = 0;
    int t0 = ms_now(), tprog = t0, rewinds = 0, stalls = 0, last_re_t = 0;
    uint32_t rate_b = 0, last_re = 0xFFFFFFFF;
    int rate_t = t0;
    while (acked < size) {
        Ack a;
        bool open = next < size && next - acked < SD_WINDOW;
        while (xQueueReceive(s_ack, &a, open ? 0 : pdMS_TO_TICKS(20)) == pdTRUE) {
            if (a.status == SD_STREAM && a.off > acked) acked = a.off, tprog = ms_now(), stalls = 0;
            else if (a.status == SD_RESYNC && a.off >= acked && a.off <= next && !(a.off == last_re && ms_now() - last_re_t < 100)) {
                acked = a.off, next = a.off, tprog = ms_now(), rewinds++;   // (the same gap again, from pieces still on their way: once is enough)
                last_re = a.off, last_re_t = ms_now();
            }
            else if (a.status == SD_FAIL) { snprintf(msg, msgn, a.off ? "too big for Core 2" : "Core 2 couldn't take it"); return false; }
            if (next < acked) next = acked;
            open = next < size && next - acked < SD_WINDOW;
        }
        j.cyd_in = acked;
        int now = ms_now();
        if (now - rate_t >= 150) {   // the speed, smoothed
            uint32_t r = (uint32_t)((acked - rate_b) * 1000ull / (now - rate_t));
            j.rate = j.rate ? (j.rate * 6 + r * 4) / 10 : r;
            rate_b = acked, rate_t = now;
        }
        if (acked >= size) break;
        if (open) {
            if (next < bstart || next >= bstart + blen) {
                if (fseek(f, next, SEEK_SET) != 0 || (blen = fread(buf, 1, 8192, f)) == 0) { snprintf(msg, msgn, "read error"); return false; }
                bstart = next;
            }
            int n = (int)std::min<uint32_t>(std::min<uint32_t>(CH, size - next), bstart + blen - next);
            pkt[0] = (uint8_t)next, pkt[1] = (uint8_t)(next >> 8), pkt[2] = (uint8_t)(next >> 16), pkt[3] = (uint8_t)(next >> 24);
            memcpy(pkt + 4, buf + (next - bstart), n);
            lnk::send(L_SD_DATA, pkt, 4 + n);
            next += n;
        } else if (now - tprog > 300) {   // nothing heard: from the last place it confirmed
            ESP_LOGW(TAG, "cyd: stalled at %u (sent %u), again from there", (unsigned)acked, (unsigned)next);
            next = acked, tprog = now;
            if (++stalls > 15) { snprintf(msg, msgn, "the link to Core 2 keeps dropping"); return false; }
        }
    }
    int ms = ms_now() - t0;
    ESP_LOGI(TAG, "cyd: streamed %u B in %d ms = %u KB/s at %u baud (%d resyncs)", (unsigned)size, ms, (unsigned)(size * 1000ull / 1024 / (ms ? ms : 1)),
             (unsigned)lnk::baud(), rewinds);
    return true;
}

// the old way (a CYD without PSRAM): 4 KB at a time, each written to its flash before the next
static bool blocks_cyd(Job &j, FILE *f, uint32_t size, char *msg, size_t msgn)
{
    static uint8_t pkt[4 + 480];
    uint32_t off = 0;
    int tries = 0;
    Ack a;
    while (off < size) {
        uint32_t end = std::min<uint32_t>((off / 4096 + 1) * 4096, size);   // to the next 4 KB boundary: the CYD's block
        fseek(f, off, SEEK_SET);
        for (uint32_t o = off; o < end; o += 480) {
            int n = (int)std::min<uint32_t>(480, end - o);
            if ((int)fread(pkt + 4, 1, n, f) != n) { snprintf(msg, msgn, "read error"); return false; }
            pkt[0] = (uint8_t)o; pkt[1] = (uint8_t)(o >> 8); pkt[2] = (uint8_t)(o >> 16); pkt[3] = (uint8_t)(o >> 24);
            lnk::send(L_SD_DATA, pkt, 4 + n);
        }
        bool moved = false;
        while (wait_ack(&a, 1000)) {
            if (a.status == SD_READY && a.off >= end) { off = a.off; moved = true; break; }
            if (a.status == SD_RESYNC) { off = a.off; moved = true; break; }
            if (a.status == SD_FAIL) { snprintf(msg, msgn, "Core 2 couldn't write it"); return false; }
        }
        if (!moved && ++tries > 12) { snprintf(msg, msgn, "the link to Core 2 keeps dropping"); return false; }
        if (moved) tries = 0;
        j.cyd_in = j.cyd_written = off;
    }
    xQueueReset(s_ack);
    for (int t = 0; t < 3; t++) {
        lnk::send(L_SD_END, nullptr, 0);
        if (wait_ack(&a, 8000)) {
            if (a.status == SD_DONE) return true;
            if (a.status == SD_FAIL) break;
        }
    }
    snprintf(msg, msgn, "Core 2's copy didn't check out");
    return false;
}

// After a stream: Core 2 writes its flash (SD_FLASH as it goes, then SD_DONE). Asked again now and then,
// as an answer can be lost while this chip writes its own flash.
static bool wait_cyd(Job &j, int quiet_ms)
{
    Ack a;
    int last = ms_now(), asked = 0;
    for (;;) {
        if (wait_ack(&a, 200)) {
            if (a.status == SD_DONE) { j.cyd_written = j.cyd_size; return true; }
            if (a.status == SD_FAIL) { snprintf(j.msg, sizeof j.msg, "Core 2's copy didn't check out"); return false; }
            if (a.status == SD_FLASH) { if (a.off > j.cyd_written) j.cyd_written = a.off; last = ms_now(); }
            if (a.status == SD_RESYNC || (a.status == SD_STREAM && a.off < j.cyd_size)) { snprintf(j.msg, sizeof j.msg, "Core 2 lost part of it"); return false; }
        }
        int now = ms_now();
        if (now - asked > 1000) { asked = now; lnk::send(L_SD_END, nullptr, 0); }
        if (now - last > quiet_ms) { snprintf(j.msg, sizeof j.msg, "Core 2 stopped answering"); return false; }
    }
}

// starts Core 2's half: false = failed (msg); *have = it holds it already, *stream = it streams
static bool begin_cyd(Job &j, const std::string &path, uint32_t *size, bool *have, bool *stream)
{
    uint32_t id;
    if (!image_id(path, size, &id)) { snprintf(j.msg, sizeof j.msg, "can't read Core 2's half"); return false; }
    if (!lnk::cyd_alive()) { snprintf(j.msg, sizeof j.msg, "Core 2 isn't answering"); return false; }
    xQueueReset(s_ack);
    uint8_t b[8 + 1 + 31 + 1] = {(uint8_t)*size, (uint8_t)(*size >> 8), (uint8_t)(*size >> 16), (uint8_t)(*size >> 24),
                                 (uint8_t)id, (uint8_t)(id >> 8), (uint8_t)(id >> 16), (uint8_t)(id >> 24)};
    int k = (int)std::min<size_t>(j.app.dir.size(), 31), bn = 8;
    b[bn++] = (uint8_t)k;   // the app's folder: Core 2 keeps Maps and Notes in slots of their own, the rest in its cache
    memcpy(b + bn, j.app.dir.data(), k);
    bn += k;
    b[bn++] = SDF_STREAM;
    Ack a;
    bool got = false;
    for (int t = 0; t < 3 && !got; t++) {
        int t0 = ms_now();
        lnk::send(L_SD_BEGIN, b, bn);
        got = wait_ack(&a, 15000);   // (a CYD without PSRAM erases first)
        ESP_LOGI(TAG, "cyd: BEGIN %u B -> %s %d in %d ms", (unsigned)*size, got ? "status" : "nothing", got ? a.status : -1, ms_now() - t0);
    }
    if (!got) { snprintf(j.msg, sizeof j.msg, "Core 2 didn't answer"); return false; }
    *have = a.status == SD_HAVE, *stream = a.status == SD_STREAM;
    if (*have || *stream || a.status == SD_READY) return true;
    snprintf(j.msg, sizeof j.msg, a.off ? "too big for Core 2" : "Core 2 couldn't start");
    return false;
}

static void job_task(void *arg)
{
    Job &j = *(Job *)arg;
    const esp_partition_t *part = part_for(j.app.dir);
    std::string cyd_path = std::string(ROOT) + "/" + j.app.dir + "/" + cyd_dir(lnk::cyd_kind()) + ".bin";
    int t0 = ms_now();
    bool ok = part != nullptr, stream = false;
    if (!ok) snprintf(j.msg, sizeof j.msg, "no room for apps on Core 1");
    // Core 2's half first (an app without one runs on Core 1 alone)
    j.app.cyd_size = file_size(cyd_path);
    if (ok && j.app.cyd_size > 0) {
        j.cyd_side = true;
        uint32_t size = 0;
        bool have = false;
        ok = begin_cyd(j, cyd_path, &size, &have, &stream);
        j.cyd_size = size;
        if (ok && have) j.core2 = C2_READY, j.cyd_in = j.cyd_written = size;
        else if (ok) {
            FILE *f = fopen(cyd_path.c_str(), "rb");
            if (!f) { snprintf(j.msg, sizeof j.msg, "can't open Core 2's half"); ok = false; }
            else {
                j.stage = IS_SEND, j.core2 = C2_RECV;
                ok = stream ? stream_cyd(j, f, size, j.msg, sizeof j.msg) : blocks_cyd(j, f, size, j.msg, sizeof j.msg);
                fclose(f);
                j.rate = 0;
                j.core2 = !ok ? C2_FAIL : stream ? C2_WRITE : C2_READY;
            }
        } else j.core2 = C2_FAIL;
    } else j.core2 = C2_NONE;
    // this chip's own, while Core 2 writes its flash
    if (ok) { j.stage = IS_WRITE; ok = copy_cardputer(j, part); }
    if (ok && stream) {
        j.stage = IS_WAIT;
        int tw = ms_now();
        ok = wait_cyd(j, 20000);
        j.core2 = ok ? C2_READY : C2_FAIL;
        ESP_LOGI(TAG, "cyd: its flash written %d ms after ours", ms_now() - tw);
    }
    j.stage = ok ? IS_START : IS_FAIL;
    ESP_LOGI(TAG, "install %s: %s %s in %d ms", j.app.dir.c_str(), ok ? "done" : "FAILED:", ok ? "" : j.msg, ms_now() - t0);
    j.ok = ok;
    j.done = true;
    vTaskDelete(nullptr);
}

static void start_it(bool cyd_side, const std::string &name, const std::string &dir)
{
    const esp_partition_t *part = part_for(dir);
    if (!part) return;
    // no half for this CYD: tell it, so it says the app runs below rather than "waiting for the Cardputer"
    if (!cyd_side && lnk::cyd_alive()) for (int t = 0; t < 3; t++) { lnk::send(L_ALONE, name.data(), (int)std::min<size_t>(name.size(), 40)); vTaskDelay(pdMS_TO_TICKS(20)); }
    // the CYD first (it answers when it's ready), then this chip
    ESP_LOGI(TAG, "starting the sd slot (cyd side %d, alive %d)", cyd_side, lnk::cyd_alive());
    if (cyd_side && lnk::cyd_alive()) {
        uint8_t a = LAUNCH_SD;
        int got;
        lnk::take_launch_ok(&got);
        for (int t = 0; t < 15; t++) {
            lnk::send(L_LAUNCH, &a, 1);
            vTaskDelay(pdMS_TO_TICKS(100));
            if (lnk::take_launch_ok(&got) && got == LAUNCH_SD) break;
        }
    }
    nvs_handle_t h;
    if (nvs_open("tdk", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_u8(h, "mode", 0);
        // which CYD is up there (CYDK_*): an app's Cardputer half reads it ("tdk"/"cydkind") to run its link
        // at the speed its CYD half for that board uses (5 Mbaud on a CYD-S3, 2 on the others)
        if (lnk::cyd_alive()) nvs_set_u8(h, "cydkind", lnk::cyd_kind());
        nvs_commit(h);
        nvs_close(h);
    }
    if (esp_ota_set_boot_partition(part) != ESP_OK) return;
    vTaskDelay(pdMS_TO_TICKS(50));
    esp_restart();
}

// the screens' fit as the user lined them up in Rollaway (NVS "rollaway"/"set": "ROL2", gap, offset)
static inst::Fit load_fit()
{
    inst::Fit fit;
    nvs_handle_t h;
    if (nvs_open("rollaway", NVS_READONLY, &h) != ESP_OK) return fit;
    uint8_t b[64];
    size_t n = sizeof b;
    if (nvs_get_blob(h, "set", b, &n) == ESP_OK && n >= 12) {
        uint32_t m;
        float gap, off;
        memcpy(&m, b, 4), memcpy(&gap, b + 4, 4), memcpy(&off, b + 8, 4);
        if (m == 0x524F4C32 && gap > 0 && gap < 80 && off > -30 && off < 30) fit.gap = gap, fit.off = off;
    }
    nvs_close(h);
    return fit;
}

// ---------------------------------------------------------------- the pages
class Install : public Page {
public:
    explicit Install(const App &a) : fit_(load_fit())
    {
        job_ = new Job();
        job_->app = a;
        job_->cp_size = a.cp_size > 0 ? (uint32_t)a.cp_size : 0;   // known from the start: the dial shares itself out right
    }
    uint8_t page_id() override { return P_INSTALL; }
    int icon() override { return I_SD; }
    // The copy needs memory that Home, after a while with Wi-Fi up, may not have in one piece:
    // this page gives the screen's full frame back (it draws in bands meanwhile), and the copy
    // starts once that has happened, on the other core so this screen keeps moving.
    bool heavy() override { return true; }
    bool animating() override { return true; }
    ~Install() override { if (job_ && job_->done) delete job_; }   // a running job keeps its memory
    void key(const kbd::Event &e) override { if (job_->done && !job_->ok && e.nav == kbd::N_BACK) nav::pop(); }
    void touch(uint8_t action, uint8_t) override { if (action == TA_BACK && job_->done && !job_->ok) nav::pop(); }
    void tick(float dt) override
    {
        t_ += dt;
        // the lane's clock: a flash write stops this screen for a moment, and the lane then carries on
        // from where it stood rather than jumping ahead
        anim_ += dt < 0.034f ? dt : 0.034f;
        Job &j = *job_;
        if (!running_ && !j.done && t_ >= next_try_) {
            BaseType_t r = xTaskCreatePinnedToCore(job_task, "sdcopy", 6144, job_, 3, nullptr, 1);
            ESP_LOGI(TAG, "install %s: task %s, free internal %u B, largest %u B", j.app.dir.c_str(), r == pdPASS ? "started" : "NOT STARTED",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            if (r == pdPASS) running_ = true;
            else if (t_ > 3) {   // still no room: say so rather than wait for ever
                snprintf(j.msg, sizeof j.msg, "not enough memory: restart and try again");
                j.stage = IS_FAIL;
                j.done = true;
            } else next_try_ = t_ + 0.25f;
        }
        // Core 1's dial: sending Core 2's half counts once, writing its own twice (it takes about that long)
        uint32_t cs = (j.core2 == C2_NONE || (j.core2 == C2_READY && !j.cyd_in)) ? 0 : j.cyd_size;
        float want = j.stage == IS_START || j.stage == IS_WAIT ? 1 : 0;
        if (!want && (cs || j.cp_size)) want = (j.cyd_in * 1.0f + j.cp_done * 2.0f) / (cs * 1.0f + (j.cp_size ? j.cp_size : 1) * 2.0f);
        // eased, and only ever forward: flash is written in pieces with a frame between, so it climbs a little every ~0.1 s
        if (want > pct_) pct_ = th::approach(pct_, want, 10, dt);
        // the lane flows from the moment the page opens until both halves are in (not for an app with no Core 2 half)
        bool busy = j.stage != IS_START && j.stage != IS_FAIL && j.core2 != C2_NONE && j.core2 != C2_FAIL;
        flow_ = th::approach(flow_, busy ? 1.0f : 0.0f, busy ? 9 : 14, dt);
        if (j.done && j.ok && !went_) { went_ = true; launched_at_ = t_; }
        if (went_ && !started_ && t_ - launched_at_ > 0.5f) { started_ = true; start_it(j.cyd_side, j.app.name, j.app.dir); toast(2, "Couldn't start it"); nav::pop(); }
    }
    void draw(Gfx &g) override
    {
        Job &j = *job_;
        inst::View v;
        char detail[48] = "", rate[24] = "", sub[24] = "";
        v.name = j.app.name.c_str();
        v.accent = j.app.accent > 1 ? j.app.accent : sys::accent();
        v.pct = pct_, v.flow = flow_, v.t = anim_, v.fit = fit_;
        v.state = inst::CV_BUSY;
        switch (j.stage) {
            case IS_CHECK: v.doing = "Getting ready"; break;
            case IS_SEND:
                v.doing = "Sending to Core 2";
                inst::size_text(detail, sizeof detail, "", j.cyd_in, j.cyd_size);
                if (j.rate) inst::rate_text(rate, sizeof rate, sub, sizeof sub, j.rate, lnk::baud());
                break;
            case IS_WRITE: v.doing = "Installing on Core 1"; inst::size_text(detail, sizeof detail, "", j.cp_done, j.cp_size); break;
            case IS_WAIT: v.state = inst::CV_READY, v.doing = "Waiting for Core 2", v.detail = "it's installing its half"; break;
            case IS_START: v.state = inst::CV_READY, v.doing = "Starting"; break;
            default: v.state = inst::CV_FAIL, v.doing = "Couldn't install it", v.detail = j.msg, v.rate = "Esc goes back"; break;
        }
        if (detail[0]) v.detail = detail;
        if (rate[0]) v.rate = rate, v.rate_sub = sub;
        inst::draw_core1(g, v);
    }
    void sync(bool all) override
    {
        Job &j = *job_;
        InstallMsg m = {};
        m.stage = (uint8_t)j.stage, m.pct = (uint8_t)(pct_ * 100 + 0.5f), m.core2 = (uint8_t)j.core2;
        m.pct2 = (uint8_t)(j.cyd_size ? (j.cyd_in * 35ull + j.cyd_written * 65ull) / j.cyd_size : 0);
        m.accent = j.app.accent > 1 ? j.app.accent : sys::accent();
        m.kbps = (uint16_t)(j.rate / 1024);
        m.baud = lnk::baud();
        m.gap10 = (int16_t)lroundf(fit_.gap * 10), m.off10 = (int16_t)lroundf(fit_.off * 10);
        snprintf(m.name, sizeof m.name, "%s", j.app.name.c_str());
        snprintf(m.err, sizeof m.err, "%s", j.stage == IS_FAIL ? j.msg : "");
        if (all || memcmp(&m, &sent_, sizeof m)) { lnk::send(L_INSTALL, &m, sizeof m); sent_ = m; }
    }

private:
    inst::Fit fit_;
    Job *job_;
    InstallMsg sent_ = {};
    bool went_ = false, started_ = false, running_ = false;   // started_: launched; running_: the copy task
    float t_ = 0, anim_ = 0, launched_at_ = 0, next_try_ = 0.05f, pct_ = 0, flow_ = 0;
};

class List : public MenuPage {
public:
    List() : MenuPage("SD Apps", I_SD, th::c565(255, 179, 0)) { rebuild(); on_tick = [this] { if (s_usb_files) { s_usb_files = 0; rebuild(); } }; }
    void enter() override { rebuild(); MenuPage::enter(); }
    void rebuild()
    {
        items.clear();
        if (!sdcard::mounted() && !sdcard::mount()) {
            items.push_back({"No SD card", nullptr, nullptr, nullptr, MI_DISABLED});
            items.push_back({"(FAT32 or exFAT)", nullptr, nullptr, nullptr, MI_DISABLED});
            return;
        }
        scan(apps_);
        for (auto &a : apps_) {
            MenuItem it;
            it.label = a.name;
            Held h;
            const esp_partition_t *p = part_for(a.dir);
            bool ready = p && held(p, &h) && a.dir == h.dir;
            long kb = (a.cp_size + (a.cyd_size > 0 ? a.cyd_size : 0)) / 1024;
            std::string v = ready ? "ready" : std::to_string(kb) + " KB";
            it.value = [v] { return v; };
            App copy = a;
            it.action = [copy] { nav::push(new Install(copy)); };
            items.push_back(it);
        }
        if (apps_.empty()) {
            items.push_back({"No apps on the card yet", nullptr, nullptr, nullptr, MI_DISABLED});
            items.push_back({"Put them in /tinydeck/apps", nullptr, nullptr, nullptr, MI_DISABLED});
        }
        if (sel_ >= (int)items.size()) sel_ = 0;
    }

private:
    std::vector<App> apps_;
};

// ---------------------------------------------------------------- files from the PC, over USB
// Frame (both ways): A5 55 | cmd | len LE16 | payload | CRC16. Commands: 1 open path for writing,
// 2 data, 3 close, 4 make a folder. The answer to each: A5 56 | status (1 ok, 0 failed) | u32.
static void usb_reply(uint8_t st, uint32_t v)
{
    uint8_t r[7] = {0xA5, 0x56, st, (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
    usb_serial_jtag_write_bytes(r, sizeof r, pdMS_TO_TICKS(100));
}
static void mkdirs(const std::string &path)
{
    for (size_t i = 4; i < path.size(); i++)
        if (path[i] == '/') ::mkdir(path.substr(0, i).c_str(), 0775);
    ::mkdir(path.c_str(), 0775);
}
static void usb_task(void *)
{
    static uint8_t frame[5 + 4096 + 2];
    int state = 0, pos = 0, need = 0;
    FILE *f = nullptr;
    uint32_t written = 0;
    uint8_t rx[512];
    for (;;) {
        int n = usb_serial_jtag_read_bytes(rx, sizeof rx, pdMS_TO_TICKS(100));
        for (int i = 0; i < n; i++) {
            uint8_t c = rx[i];
            if (state == 0) { if (c == 0xA5) state = 1; continue; }
            if (state == 1) { state = c == 0x55 ? 2 : (c == 0xA5 ? 1 : 0); pos = 0; continue; }
            frame[pos++] = c;
            if (state == 2) {
                if (pos == 3) { need = frame[1] | frame[2] << 8; state = need <= 4096 ? 3 : 0; }
                continue;
            }
            if (pos < 3 + need + 2) continue;
            state = 0;
            uint16_t crc = frame[3 + need] | frame[4 + need] << 8;
            if (crc != link_crc16(frame, 3 + need, 0xFFFF)) { usb_reply(0, 0); continue; }
            uint8_t cmd = frame[0];
            const uint8_t *p = frame + 3;
            if (!sdcard::mounted() && !sdcard::mount()) { usb_reply(0, 0); continue; }
            if (cmd == 1 || cmd == 4) {
                std::string path = std::string("/sd/") + std::string((const char *)p, need);
                if (cmd == 4) { mkdirs(path); usb_reply(1, 0); continue; }
                if (f) fclose(f);
                size_t sl = path.rfind('/');
                if (sl != std::string::npos) mkdirs(path.substr(0, sl));
                f = fopen(path.c_str(), "wb");
                written = 0;
                usb_reply(f ? 1 : 0, 0);
            } else if (cmd == 2) {
                bool ok = f && fwrite(p, 1, need, f) == (size_t)need;
                if (ok) written += need;
                usb_reply(ok, written);
            } else if (cmd == 3) {
                bool ok = f && fclose(f) == 0;
                f = nullptr;
                usb_reply(ok, written);
                if (ok) s_usb_files = s_usb_files + 1;
            } else usb_reply(0, 0);
        }
    }
}

// ---------------------------------------------------------------- for the home screen
static int s_gen;   // goes up with each look at the card
void rescan() { scan(s_apps); s_gen++; }
int generation() { return s_gen; }
int count() { return (int)s_apps.size(); }
const char *dir_of(int i) { return i >= 0 && i < (int)s_apps.size() ? s_apps[i].dir.c_str() : ""; }
void describe(int i, HomeApp *h)
{
    memset(h, 0, sizeof *h);
    if (i < 0 || i >= (int)s_apps.size()) return;
    const App &a = s_apps[i];
    snprintf(h->name, sizeof h->name, "%s", a.name.c_str());
    snprintf(h->tagline, sizeof h->tagline, "%s", a.tagline.c_str());
    h->icon = a.icon, h->cat = CAT_APPS, h->tool = HOME_SD, h->sd = (uint8_t)i, h->accent = a.accent;
}
Page *open(int i)
{
    if (i < 0 || i >= (int)s_apps.size()) return nullptr;
    return new Install(s_apps[i]);
}
bool changed()   // files came from the PC since the last look
{
    if (!s_usb_files) return false;
    s_usb_files = 0;
    return true;
}

void start()
{
    s_ack = xQueueCreate(32, sizeof(Ack));
    sdcard::mount();
    usb_serial_jtag_driver_config_t cfg = {};
    cfg.rx_buffer_size = 8192;
    cfg.tx_buffer_size = 1024;
    if (usb_serial_jtag_driver_install(&cfg) == ESP_OK) {
        usb_serial_jtag_vfs_use_driver();   // the log shares the port
        xTaskCreatePinnedToCore(usb_task, "usbrx", 6144, nullptr, 3, nullptr, 0);
    }
    ESP_LOGI(TAG, "SD %s", sdcard::mounted() ? "mounted" : "not found");
    scan(s_apps);
}
}  // namespace sdapps

Page *make_sdapps() { return new sdapps::List(); }
