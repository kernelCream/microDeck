// Apps on the SD card. Each is a folder in /sd/tinydeck/apps:
//     info.txt        name=..., tagline=..., about=...   (optional)
//     cardputer.bin   the Cardputer's app image
//     cyd.bin         the CYD's app image (optional)
// The one picked is copied into the "sd" slot of both chips (the CYD's half over the link), then
// both restart into it. The slot remembers what it holds, so the same app starts at once next time.
//
// And from the PC: tools/push.py sends files over USB straight onto the card (no need to take it out).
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

struct App { std::string dir, name, tagline; long cp_size = 0, cyd_size = 0; };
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
            }
            fclose(f);
        }
        out.push_back(a);
    }
    closedir(d);
    std::sort(out.begin(), out.end(), [](const App &x, const App &y) { return strcasecmp(x.name.c_str(), y.name.c_str()) < 0; });
}

// what the slot holds: size and CRC of the image last written there
struct Held { uint32_t size, crc; char dir[32]; };
static bool held(Held *h)
{
    nvs_handle_t n;
    if (nvs_open("sdapps", NVS_READONLY, &n) != ESP_OK) return false;
    size_t len = sizeof *h;
    bool ok = nvs_get_blob(n, "cp", h, &len) == ESP_OK && len == sizeof *h;
    nvs_close(n);
    return ok;
}
static void set_held(const Held &h)
{
    nvs_handle_t n;
    if (nvs_open("sdapps", NVS_READWRITE, &n) != ESP_OK) return;
    nvs_set_blob(n, "cp", &h, sizeof h);
    nvs_commit(n);
    nvs_close(n);
}
static bool file_crc(const std::string &p, uint32_t *size, uint32_t *crc)
{
    FILE *f = fopen(p.c_str(), "rb");
    if (!f) return false;
    static uint8_t buf[4096];
    uint32_t c = 0, n = 0;
    size_t got;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) { c = esp_rom_crc32_le(c, buf, got); n += got; }
    fclose(f);
    *size = n;
    *crc = c;
    return true;
}

// ---------------------------------------------------------------- the copying (its own task)
struct Job {
    App app;
    volatile int stage = 0;     // 0 checking, 1 this chip, 2 the CYD, 3 starting, 9 failed
    volatile int pct = 0;
    volatile bool done = false, ok = false, cyd_side = false;
    char msg[64] = "";
};

static bool wait_ack(Ack *a, int ms) { return xQueueReceive(s_ack, a, pdMS_TO_TICKS(ms)) == pdTRUE; }

static bool copy_cardputer(Job &j, const esp_partition_t *part)
{
    std::string path = std::string(ROOT) + "/" + j.app.dir + "/cardputer.bin";
    uint32_t size, crc;
    int t0 = ms_now();
    if (!file_crc(path, &size, &crc)) { snprintf(j.msg, sizeof j.msg, "can't read cardputer.bin"); return false; }
    ESP_LOGI(TAG, "cp: crc of %u B took %d ms", (unsigned)size, ms_now() - t0);
    if (size > part->size) { snprintf(j.msg, sizeof j.msg, "too big for the slot (%u KB)", (unsigned)(part->size / 1024)); return false; }
    Held h;
    uint8_t magic = 0;
    esp_partition_read(part, 0, &magic, 1);
    if (held(&h) && h.size == size && h.crc == crc && magic == 0xE9) { ESP_LOGI(TAG, "cp: already in the slot"); j.pct = 100; return true; }   // already there
    FILE *f = fopen(path.c_str(), "rb");
    if (!f) { snprintf(j.msg, sizeof j.msg, "can't open cardputer.bin"); return false; }
    esp_ota_handle_t oh;
    t0 = ms_now();
    esp_err_t be = esp_ota_begin(part, size, &oh);
    ESP_LOGI(TAG, "cp: ota_begin (erase) -> %s in %d ms", esp_err_to_name(be), ms_now() - t0);
    if (be != ESP_OK) { fclose(f); snprintf(j.msg, sizeof j.msg, "can't erase the slot"); return false; }
    t0 = ms_now();
    static uint8_t buf[4096];
    uint32_t done = 0;
    size_t got;
    bool ok = true;
    while ((got = fread(buf, 1, sizeof buf, f)) > 0) {
        if (esp_ota_write(oh, buf, got) != ESP_OK) { ok = false; break; }
        done += got;
        j.pct = (int)(done * 100ull / size);
    }
    fclose(f);
    ESP_LOGI(TAG, "cp: wrote %u B in %d ms (ok=%d)", (unsigned)done, ms_now() - t0, ok);
    if (!ok || esp_ota_end(oh) != ESP_OK) { snprintf(j.msg, sizeof j.msg, "the image didn't check out"); return false; }
    Held nh = {size, crc, {0}};
    strncpy(nh.dir, j.app.dir.c_str(), sizeof nh.dir - 1);
    set_held(nh);
    return true;
}

// A CYD half (an SD app's cyd.bin, or a built-in app's /tinydeck/cyd/<name>.bin) into the CYD's "sd"
// slot. The CYD says at once when it already holds that image.
static bool copy_cyd_file(const std::string &path, volatile int *pct_out, char *msg, size_t msgn)
{
    struct { volatile int &pct; char *msg; } j{*pct_out, msg};
    uint32_t size, crc;
    if (!file_crc(path, &size, &crc)) { snprintf(j.msg, msgn, "can't read %s", path.c_str() + path.rfind('/') + 1); return false; }
    if (!lnk::cyd_alive()) { snprintf(j.msg, msgn, "the CYD isn't answering"); return false; }
    xQueueReset(s_ack);
    uint8_t b[8] = {(uint8_t)size, (uint8_t)(size >> 8), (uint8_t)(size >> 16), (uint8_t)(size >> 24),
                    (uint8_t)crc, (uint8_t)(crc >> 8), (uint8_t)(crc >> 16), (uint8_t)(crc >> 24)};
    Ack a;
    bool got = false;
    for (int t = 0; t < 3 && !got; t++) {
        int t0 = ms_now();
        lnk::send(L_SD_BEGIN, b, 8);
        got = wait_ack(&a, 15000);   // it erases first
        ESP_LOGI(TAG, "cyd: BEGIN try %d (%u B) -> %s status %d off %u in %d ms", t, (unsigned)size, got ? "ack" : "nothing", got ? a.status : -1, got ? (unsigned)a.off : 0, ms_now() - t0);
    }
    if (!got) { snprintf(j.msg, msgn, "the CYD didn't answer"); return false; }
    if (a.status == SD_HAVE) { j.pct = 100; return true; }
    if (a.status != SD_READY) { snprintf(j.msg, msgn, a.off ? "too big for the CYD's slot" : "the CYD couldn't start"); return false; }
    FILE *f = fopen(path.c_str(), "rb");
    ESP_LOGI(TAG, "cyd: opened cyd.bin: %s", f ? "ok" : "FAILED");
    if (!f) { snprintf(j.msg, msgn, "can't open cyd.bin"); return false; }
    static uint8_t pkt[4 + 480];
    uint32_t off = 0;
    int tries = 0;
    while (off < size) {
        uint32_t end = std::min<uint32_t>((off / 4096 + 1) * 4096, size);   // to the next 4 KB boundary: the CYD's block
        fseek(f, off, SEEK_SET);
        for (uint32_t o = off; o < end; o += 480) {
            int n = (int)std::min<uint32_t>(480, end - o);
            if ((int)fread(pkt + 4, 1, n, f) != n) { fclose(f); snprintf(j.msg, msgn, "read error"); return false; }
            pkt[0] = (uint8_t)o; pkt[1] = (uint8_t)(o >> 8); pkt[2] = (uint8_t)(o >> 16); pkt[3] = (uint8_t)(o >> 24);
            lnk::send(L_SD_DATA, pkt, 4 + n);
        }
        // the CYD answers when it has written this much
        bool moved = false;
        while (wait_ack(&a, 1000)) {
            if (a.status == SD_READY && a.off >= end) { off = a.off; moved = true; break; }
            if (a.status == SD_RESYNC) { off = a.off; moved = true; break; }
            if (a.status == SD_FAIL) { fclose(f); snprintf(j.msg, msgn, "the CYD couldn't write"); return false; }
        }
        if (!moved) ESP_LOGW(TAG, "cyd: no progress at %u (try %d)", (unsigned)off, tries + 1);
        if (!moved && ++tries > 12) { fclose(f); snprintf(j.msg, msgn, "the link keeps dropping"); return false; }
        if (moved) tries = 0;
        if (moved && (off & 0xFFFF) < 4096) ESP_LOGI(TAG, "cyd: at %u", (unsigned)off);
        j.pct = (int)(off * 100ull / size);
    }
    fclose(f);
    xQueueReset(s_ack);
    for (int t = 0; t < 3; t++) {
        lnk::send(L_SD_END, nullptr, 0);
        if (wait_ack(&a, 8000)) {
            if (a.status == SD_DONE) return true;
            if (a.status == SD_FAIL) break;
        }
    }
    ESP_LOGW(TAG, "cyd: END not confirmed");
    snprintf(j.msg, msgn, "the CYD's copy didn't check out");
    return false;
}

static bool copy_cyd(Job &j)
{
    return copy_cyd_file(std::string(ROOT) + "/" + j.app.dir + "/cyd.bin", &j.pct, j.msg, sizeof j.msg);
}

bool send_cyd_half(const char *path, volatile int *pct, char *msg, size_t msgn)
{
    return copy_cyd_file(path, pct, msg, msgn);
}

static void job_task(void *arg)
{
    Job &j = *(Job *)arg;
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, "sd");
    bool ok = part != nullptr;
    ESP_LOGI(TAG, "install %s: cp %ld B, cyd %ld B, cyd alive %d", j.app.dir.c_str(), j.app.cp_size, j.app.cyd_size, lnk::cyd_alive());
    if (!ok) snprintf(j.msg, sizeof j.msg, "this TinyDeck has no \"sd\" slot");
    if (ok) { j.stage = 1; j.pct = 0; ok = copy_cardputer(j, part); }
    if (ok && j.app.cyd_size > 0) { j.cyd_side = true; j.stage = 2; j.pct = 0; ok = copy_cyd(j); }
    if (ok) j.stage = 3;
    else j.stage = 9;
    ESP_LOGI(TAG, "install %s: %s %s", j.app.dir.c_str(), ok ? "done" : "FAILED:", ok ? "" : j.msg);
    j.ok = ok;
    j.done = true;
    vTaskDelete(nullptr);
}

static void start_it(bool cyd_side)
{
    const esp_partition_t *part = esp_partition_find_first(ESP_PARTITION_TYPE_APP, ESP_PARTITION_SUBTYPE_ANY, "sd");
    if (!part) return;
    // the CYD first (it answers when it's ready), then this chip
    ESP_LOGI(TAG, "starting the sd slot (cyd side %d, alive %d)", cyd_side, lnk::cyd_alive());
    if (cyd_side && lnk::cyd_alive()) {
        uint8_t a = A_SDAPPS;
        int got;
        lnk::take_launch_ok(&got);
        for (int t = 0; t < 15; t++) {
            lnk::send(L_LAUNCH, &a, 1);
            vTaskDelay(pdMS_TO_TICKS(100));
            if (lnk::take_launch_ok(&got) && got == A_SDAPPS) break;
        }
    }
    nvs_handle_t h;
    if (nvs_open("tdk", NVS_READWRITE, &h) == ESP_OK) { nvs_set_u8(h, "mode", 0); nvs_commit(h); nvs_close(h); }
    if (esp_ota_set_boot_partition(part) != ESP_OK) return;
    vTaskDelay(pdMS_TO_TICKS(50));
    esp_restart();
}

// ---------------------------------------------------------------- the pages
class Install : public TextPage {
public:
    explicit Install(const App &a) : TextPage(a.name.c_str(), "", I_SD), name_(a.name)
    {
        job_ = new Job();
        job_->app = a;
    }
    // The copy needs memory that Home, after a while with Wi-Fi up, may not have in one piece:
    // this page gives the screen's full frame back (it draws in bands meanwhile), and the copy
    // starts once that has happened, on the other core so this screen keeps moving.
    bool heavy() override { return true; }
    ~Install() override { if (job_ && job_->done) delete job_; }   // a running job keeps its memory
    void key(const kbd::Event &e) override { if (job_->done && !job_->ok && e.nav == kbd::N_BACK) nav::pop(); }
    void tick(float dt) override
    {
        t_ += dt;
        Job &j = *job_;
        if (!running_ && !j.done && t_ >= next_try_) {
            BaseType_t r = xTaskCreatePinnedToCore(job_task, "sdcopy", 6144, job_, 3, nullptr, 1);
            ESP_LOGI(TAG, "install %s: task %s, free internal %u B, largest %u B", j.app.dir.c_str(), r == pdPASS ? "started" : "NOT STARTED",
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
            if (r == pdPASS) running_ = true;
            else if (t_ > 3) {   // still no room: say so rather than wait for ever
                snprintf(j.msg, sizeof j.msg, "not enough memory free.\nRestart the TinyDeck and try again");
                j.stage = 9;
                j.done = true;
            } else next_try_ = t_ + 0.25f;
        }
        if ((hb_ -= dt) <= 0) {
            hb_ = 1;
            ESP_LOGI(TAG, "ui: stage %d %d%%, free internal %u B, largest %u B", j.stage, j.pct,
                     (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL));
        }
        char b[160];
        static const char *const ST[] = {"Checking...", "Copying into the Cardputer", "Sending to the CYD", "Starting"};
        if (j.stage == 9) snprintf(b, sizeof b, "Couldn't install it:\n%s\n\nEsc goes back.", j.msg);
        else snprintf(b, sizeof b, "%s  %d%%\n\nThe first time takes a few seconds;\nafter that it starts at once.", ST[j.stage < 4 ? j.stage : 0], j.pct);
        if (strcmp(b, last_)) { strcpy(last_, b); set_body(b); }
        if (j.done && j.ok && !went_) { went_ = true; launched_at_ = t_; }
        if (went_ && !started_ && t_ - launched_at_ > 0.4f) { started_ = true; start_it(j.cyd_side); toast(2, "Couldn't start it"); nav::pop(); }
    }
    bool animating() override { return true; }
    void draw(Gfx &g) override
    {
        TextPage::draw(g);
        Job &j = *job_;
        if (j.stage == 9) return;
        // a bar for each chip
        for (int k = 0; k < 2; k++) {
            int y = 98 + k * 15;
            int pct = j.stage > k + 1 || j.stage == 3 ? 100 : (j.stage == k + 1 ? j.pct : 0);
            if (k == 1 && !j.app.cyd_size) continue;
            g.text(8, y + 4, k ? "CYD" : "Cardputer", th::f_small(), th::DIM, lgfx::middle_left);
            g.fill(66, y, 166, 8, th::mix(th::BG, th::TEXT, 0.15f));
            g.fill(66, y, 166 * pct / 100, 8, APPS[A_SDAPPS].accent);
        }
    }

private:
    std::string name_;
    Job *job_;
    char last_[160] = "";
    bool went_ = false, started_ = false, running_ = false;   // started_: launched; running_: the copy task
    float t_ = 0, launched_at_ = 0, hb_ = 0, next_try_ = 0.05f;
};

class List : public MenuPage {
public:
    List() : MenuPage("SD Apps", I_SD, APPS[A_SDAPPS].accent) { rebuild(); on_tick = [this] { if (s_usb_files) { s_usb_files = 0; rebuild(); } }; }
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
        Held h;
        bool have = held(&h);
        for (auto &a : apps_) {
            MenuItem it;
            it.label = a.name;
            bool ready = have && a.dir == h.dir;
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

void start()
{
    s_ack = xQueueCreate(16, sizeof(Ack));
    sdcard::mount();
    usb_serial_jtag_driver_config_t cfg = {};
    cfg.rx_buffer_size = 8192;
    cfg.tx_buffer_size = 1024;
    if (usb_serial_jtag_driver_install(&cfg) == ESP_OK) {
        usb_serial_jtag_vfs_use_driver();   // the log shares the port
        xTaskCreatePinnedToCore(usb_task, "usbrx", 6144, nullptr, 3, nullptr, 0);
    }
    ESP_LOGI(TAG, "SD %s", sdcard::mounted() ? "mounted" : "not found");
}
}  // namespace sdapps

Page *make_sdapps() { return new sdapps::List(); }
