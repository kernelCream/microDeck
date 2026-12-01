// GBDuo 2's CYD firmware tested on its own, in Espressif's QEMU (tools/qemu-cyd.sh): the real follower,
// video pipeline, flash cache and tasks, driven by the real leader (shared/gblink) through a software
// loopback instead of the UART. Built only with -DGBD_SELFTEST=1 (the panel is a stub there).
//
// For each test cartridge: first this chip runs it alone and notes the console after 90 frames and the
// hash every 32 frames after that, with known buttons; then the cartridge goes to the follower over the
// link, then that console, then the same buttons, and every hash the follower reports must match.
#ifdef GBD_SELFTEST
#include "selftest.h"
#include "leader.h"
#include "console.h"
#include "gbcore.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include "freertos/semphr.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

extern const uint8_t cpu_start[] asm("_binary_cpu_instrs_gb_start");
extern const uint8_t cpu_end[] asm("_binary_cpu_instrs_gb_end");
extern const uint8_t libbet_start[] asm("_binary_libbet_gb_start");
extern const uint8_t libbet_end[] asm("_binary_libbet_gb_end");

namespace selftest {
namespace {

StreamBufferHandle_t s_to_cyd;
GlLeader *s_leader;
GlParser s_ps(64, 32);   // the CYD only ever sends small frames
SemaphoreHandle_t s_mu;

uint32_t ms() { return (uint32_t)(esp_timer_get_time() / 1000); }
void leader_write(const uint8_t *p, int n) { xStreamBufferSend(s_to_cyd, p, n, portMAX_DELAY); }
void leader_idle(int m) { vTaskDelay(pdMS_TO_TICKS(m < 1 ? 1 : m)); }

uint8_t buttons_for(uint32_t f)
{
    uint32_t x = f * 2654435761u;
    return (f / 20) % 3 == 0 ? (uint8_t)(x >> 24) : 0;   // bursts of presses
}

constexpr int N = 480, MAXH = N / GL_HASH_EVERY + 2;

bool run(const char *name, const uint8_t *rom, const uint8_t *end)
{
    const uint32_t size = (uint32_t)(end - rom);
    gbcore_cart_t c = {};
    c.rom = rom;
    c.rom_size = size;
    gl_header_fix(rom, size, &c);
    uint32_t ram_size = gl_ram_bytes(c.hdr_type, c.hdr_ram);
    uint8_t *ram = ram_size ? (uint8_t *)malloc(ram_size) : nullptr;
    if (ram) memset(ram, 0xFF, ram_size);
    c.ram = ram;
    c.ram_size = ram_size;
    const gbcore_t *core = (rom[0x143] & 0x80) ? &gbcore_cgb : &gbcore_dmg;
    static uint16_t fb[GB_W * GB_H];
    uint16_t *keep_fb = gbcore_fb;
    void (*keep_cb)(int) = gbcore_line_cb;
    gbcore_fb = fb;
    gbcore_line_cb = nullptr;
    int oe = core->open(&c);
    if (oe) { printf("@@ %s: open failed (%d), free %u largest %u\n", name, oe, (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT)); return false; }
    uint32_t aacc = 0;
    static int16_t snd[600];
    for (uint32_t f = 1; f <= 90; f++) gl_step(core, buttons_for(f), false, &aacc, snd);
    // the console at frame 90, as it would cross the link
    GlRegionW rw[8];
    int nr = gl_regions(core, ram, ram_size, rw, 8);
    uint32_t total = 0;
    for (int i = 0; i < nr; i++) total += rw[i].n;
    uint8_t *snap = (uint8_t *)malloc(total);
    if (!snap) { printf("@@ %s: no room for a %u byte snapshot\n", name, (unsigned)total); return false; }
    uint32_t o = 0;
    for (int i = 0; i < nr; i++) { memcpy(snap + o, rw[i].p, rw[i].n); o += rw[i].n; }
    const uint32_t aacc90 = aacc;
    // what the follower must arrive at
    static uint32_t ref_f[MAXH], ref_h[MAXH];
    int nh = 0;
    int64_t t0 = esp_timer_get_time();
    for (uint32_t f = 91; f <= 90 + N; f++) {
        gl_step(core, buttons_for(f), true, &aacc, snd);
        if (f % GL_HASH_EVERY == 0 && nh < MAXH) { ref_f[nh] = f; ref_h[nh] = gl_hash(core, ram, ram_size); nh++; }
    }
    int64_t alone_us = esp_timer_get_time() - t0;
    core->close();
    free(ram);
    gbcore_fb = keep_fb;
    gbcore_line_cb = keep_cb;
    printf("@@ %s (%s): alone %lld us/frame drawn, free heap %u (largest %u), snapshot %u B\n", name, core->name,
           alone_us / N, (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), (unsigned)total);

    // ---- now through the link ----
    GlLeader &L = *s_leader;
    GlHelloR hr;
    if (!L.hello(2000, &hr)) { printf("@@ %s: no hello\n", name); return false; }
    uint32_t crc = gl_crc32(0, rom, size);
    t0 = esp_timer_get_time();
    if (L.rom_query(size, crc, 2000) != 1 && !L.send_rom(rom, size, crc, nullptr, nullptr)) {
        printf("@@ %s: cartridge send failed\n", name);
        return false;
    }
    int64_t rom_us = esp_timer_get_time() - t0;
    if (L.rom_query(size, crc, 2000) != 1) { printf("@@ %s: cartridge not kept\n", name); return false; }
    GlOpen op = {};
    static uint16_t sess = 0;
    op.session = ++sess;
    op.cgb_core = core == &gbcore_cgb;
    op.hdr_type = c.hdr_type; op.hdr_rom = c.hdr_rom; op.hdr_ram = c.hdr_ram; op.hdr_sum = c.hdr_sum;
    op.rom_size = size;
    op.rom_crc = crc;
    op.ram_size = ram_size;
    op.core_struct = rw[0].n;
    op.apu_size = gbcore_apu_ctx_size();
    op.scale = (uint8_t)(sess % 4);
    int r = L.open(op, 3000);
    if (r) { printf("@@ %s: open on the follower: %d\n", name, r); return false; }
    GlRegion one = {snap, total};
    t0 = esp_timer_get_time();
    if (!L.push_state(90, aacc90, &one, 1)) { printf("@@ %s: console copy failed\n", name); return false; }
    int64_t state_us = esp_timer_get_time() - t0;
    free(snap);
    int k = 0, matched = 0;
    t0 = esp_timer_get_time();
    for (uint32_t f = 91; f <= 90 + N; f++) {
        L.input(f, buttons_for(f));
        if (k < nh && ref_f[k] == f) { L.own_hash(f, ref_h[k]); k++; }
        // as the Cardputer paces it: one frame every 16.7 ms
        int64_t due = t0 + (int64_t)(f - 90) * 16742;
        int64_t now = esp_timer_get_time();
        if (due > now) vTaskDelay(pdMS_TO_TICKS((due - now) / 1000 + 1));
        if (!L.wait_turn(f, 6, 3000)) { printf("@@ %s: follower stopped at %u\n", name, (unsigned)L.done()); return false; }
        if (L.desync()) { printf("@@ %s: DESYNC by frame %u\n", name, (unsigned)f); return false; }
    }
    L.wait_turn(90 + N, 0, 3000);
    vTaskDelay(pdMS_TO_TICKS(150));
    GlDone d = L.last();
    for (int i = 0; i < nh; i++) if (ref_f[i] == d.hframe && ref_h[i] == d.hash) matched = 1;
    printf("@@ %s: rom %lld ms, console %lld ms, %d frames; follower at %u, hash at %u %s; CYD %.1f fps run, %.1f shown, "
           "last frame %u ms; resends %u; free heap now %u\n",
           name, rom_us / 1000, state_us / 1000, N, (unsigned)d.done, (unsigned)d.hframe, matched ? "MATCHES" : "DIFFERS",
           d.fps10 / 10.0, d.shown10 / 10.0, d.frame_ms, (unsigned)L.resends, (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT));
    L.close();
    vTaskDelay(pdMS_TO_TICKS(100));
    return matched && d.done == 90 + N;
}

void task(void *)
{
    vTaskDelay(pdMS_TO_TICKS(300));
    printf("@@ start: free heap %u (largest %u), internal %u\n", (unsigned)heap_caps_get_free_size(MALLOC_CAP_8BIT),
           (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_8BIT), (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL));
    bool a = run("libbet", libbet_start, libbet_end);
    bool b = run("cpu_instrs", cpu_start, cpu_end);
    bool c = run("libbet again", libbet_start, libbet_end);   // from the cache this time
    printf("@@ %s\n@@END\n", a && b && c ? "PASS" : "FAIL");
    vTaskDelete(nullptr);
}

}  // namespace

void init()
{
    s_to_cyd = xStreamBufferCreate(16384, 1);
    s_mu = xSemaphoreCreateMutex();
    static GlLeader leader(GlIO{leader_write, ms, leader_idle});
    s_leader = &leader;
}

void start() { xTaskCreatePinnedToCore(task, "selftest", 8192, nullptr, 5, nullptr, 0); }

int read(uint8_t *buf, int n, int ticks) { return (int)xStreamBufferReceive(s_to_cyd, buf, n, ticks); }

// the follower's replies, straight into the leader
void to_leader(const uint8_t *p, int n)
{
    xSemaphoreTake(s_mu, portMAX_DELAY);   // the reader and the emulator both reply
    for (int i = 0; i < n; i++) {
        uint8_t type;
        const uint8_t *pl;
        int len;
        if (s_ps.feed(p[i], &type, &pl, &len) == GL_SYNC1) s_leader->on_frame(type, pl, len);
    }
    xSemaphoreGive(s_mu);
}

}  // namespace selftest
#endif
