// The lockstep on the PC: the Cardputer (leader) and the CYD (follower) as two processes with the real
// link code (shared/gblink) and the real cores between them, over a socket that loses, breaks and cuts
// frames. The leader sends the cartridge, the console and then only buttons; at the end both consoles
// must be bit for bit the same (their hashes are compared every 32 frames all along).
//
//   ./build/lockstep <rom> [frames] [loss%]
#include "gbcore.h"
#include "leader.h"
#include "follower.h"
#include "console.h"
#include <atomic>
#include <chrono>
#include <mutex>
#include <random>
#include <thread>
#include <vector>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

static int g_fd;
static double g_loss = 0.02;
static uint32_t g_poison_wram;   // frames at which the CYD's copy is damaged on purpose
static std::mt19937 g_rng(1234);
static std::mutex g_wmu;
static std::atomic<uint32_t> g_sent{0}, g_dropped{0};

static uint32_t now_ms()
{
    using namespace std::chrono;
    return (uint32_t)duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count();
}
static void sleep_ms(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

// A UART that now and then loses a whole frame, flips a bit or drops a byte in the middle of one.
static void lossy_write(const uint8_t *p, int n)
{
    std::lock_guard<std::mutex> lk(g_wmu);
    std::vector<uint8_t> b(p, p + n);
    std::uniform_real_distribution<double> u(0, 1);
    double r = u(g_rng);
    g_sent += n;
    if (r < g_loss / 3) { g_dropped++; return; }
    if (r < g_loss * 2 / 3) { b[g_rng() % n] ^= (uint8_t)(1 << (g_rng() % 8)); g_dropped++; }
    else if (r < g_loss) { b.erase(b.begin() + g_rng() % n); g_dropped++; }
    const uint8_t *q = b.data();
    size_t left = b.size();
    while (left) {
        ssize_t w = write(g_fd, q, left);
        if (w <= 0) return;
        q += w;
        left -= (size_t)w;
    }
}

template <class F>
static std::thread reader(F on_frame, std::atomic<bool> &quit, int max_game = GL_MAXPAY)
{
    return std::thread([on_frame, &quit, max_game] {
        GlParser ps(max_game, 32);
        uint8_t buf[4096];
        while (!quit) {
            ssize_t n = read(g_fd, buf, sizeof buf);
            if (n <= 0) { quit = true; break; }
            for (ssize_t i = 0; i < n; i++) {
                uint8_t type;
                const uint8_t *p;
                int len;
                if (ps.feed(buf[i], &type, &p, &len) == GL_SYNC1) on_frame(type, p, len);
            }
        }
    });
}

static std::vector<uint8_t> load(const char *path)
{
    std::vector<uint8_t> d;
    FILE *f = fopen(path, "rb");
    if (!f) return d;
    fseek(f, 0, SEEK_END);
    d.resize(ftell(f));
    fseek(f, 0, SEEK_SET);
    if (fread(d.data(), 1, d.size(), f) != d.size()) d.clear();
    fclose(f);
    return d;
}

static uint16_t g_fb[GB_W * GB_H];

// ================================================================ the CYD
namespace cyd {
std::vector<uint8_t> flash;
uint32_t flash_crc;
bool flash_ok;
const gbcore_t *core;
std::vector<uint8_t> ram;
uint32_t aacc;
std::atomic<bool> pause_req{false}, paused{false}, quit{false};
GlFollower *F;

int run()
{
    GlFollowerHooks h = {};
    h.write = lossy_write;
    h.ms = now_ms;
    h.hello = [](GlHelloR *r) { r->panel_mhz = 80; r->cache_kb = 2944; r->boot_id = 77; r->free_kb = 100; };
    h.rom_have = [](uint32_t size, uint32_t crc) { return (int)(flash_ok && flash.size() == size && flash_crc == crc); };
    h.rom_begin = [](uint32_t size, uint32_t crc, void (*busy)(int)) {
        flash_ok = false;
        flash.assign(size, 0xFF);
        for (int i = 0; i <= 100; i += 25) { busy(i); sleep_ms(20); }   // "erasing"
        (void)crc;
        return true;
    };
    h.rom_write = [](uint32_t off, const uint8_t *p, uint32_t n) { memcpy(flash.data() + off, p, n); return true; };
    h.rom_end = [](uint32_t size, uint32_t crc) {
        flash_ok = gl_crc32(0, flash.data(), size) == crc;
        flash_crc = crc;
        return flash_ok;
    };
    h.open = [](const GlOpen &o) -> int {
        if (!flash_ok || flash.size() != o.rom_size) return 1;
        pause_req = true;
        while (!paused) sleep_ms(1);
        if (core) core->close();
        core = o.cgb_core ? &gbcore_cgb : &gbcore_dmg;
        ram.assign(o.ram_size, 0xFF);
        gbcore_cart_t c = {};
        c.rom = flash.data();
        c.rom_size = o.rom_size;
        c.hdr_type = o.hdr_type; c.hdr_rom = o.hdr_rom; c.hdr_ram = o.hdr_ram; c.hdr_sum = o.hdr_sum;
        c.ram = ram.empty() ? nullptr : ram.data();
        c.ram_size = o.ram_size;
        if (core->open(&c)) { core = nullptr; return 2; }
        GlRegionW r[8];
        uint32_t total = 0;
        int n = gl_regions(core, ram.data(), o.ram_size, r, 8);
        for (int i = 0; i < n; i++) total += r[i].n;
        if (r[0].n != o.core_struct || gbcore_apu_ctx_size() != o.apu_size) return 3;
        (void)total;
        return 0;   // stays paused until a console arrives
    };
    h.close = [] { quit = true; };
    h.state_begin = [](uint32_t total, GlRegionW *out, int max) -> int {
        pause_req = true;
        while (!paused) sleep_ms(1);
        if (!core) return -1;
        core->keep_ptrs();
        int n = gl_regions(core, ram.data(), (uint32_t)ram.size(), out, max);
        uint32_t sum = 0;
        for (int i = 0; i < n; i++) sum += out[i].n;
        return sum == total ? n : -1;
    };
    h.state_end = [](bool ok, uint32_t frame, uint32_t a) {
        core->restore_ptrs();
        (void)frame;
        if (ok) { aacc = a; pause_req = false; }
    };
    h.cfg = [](const GlCfg &) {};
    GlFollower f(h);
    F = &f;
    std::atomic<bool> rq{false};
    std::thread rd = reader([&](uint8_t t, const uint8_t *p, int n) { f.on_frame(t, p, n); }, rq);
    std::thread tk([&] { while (!quit && !rq) { f.tick(); sleep_ms(20); } });
    pause_req = true;
    std::mt19937 rng(99);
    int16_t snd[600];
    uint32_t hframe = 0, hash = 0, drawn = 0;
    while (!quit && !rq) {
        if (pause_req) { paused = true; sleep_ms(1); continue; }
        paused = false;
        uint32_t fr;
        uint8_t b;
        if (!f.take(&fr, &b)) { std::this_thread::sleep_for(std::chrono::microseconds(200)); continue; }
        // draw some frames and not others, as the CYD does when it falls behind: must not matter
        bool draw = rng() % 3 == 0;
        if (g_poison_wram && fr == g_poison_wram) {   // flip a bit of the console's own memory
            gbcore_region_t r[GBCORE_MAX_REGIONS];
            int k = core->regions(r);
            uint8_t *m = (uint8_t *)r[k > 1 ? 1 : 0].p;
            m[k > 1 ? 100 : 600] ^= 0x10;
        }
        drawn += draw;
        gl_step(core, b, draw, &aacc, snd);
        if (fr % GL_HASH_EVERY == 0) { hframe = fr; hash = gl_hash(core, ram.data(), (uint32_t)ram.size()); }
        GlDone d = {};
        d.done = fr;
        d.hframe = hframe;
        d.hash = hash;
        f.report(d);
    }
    quit = true;
    tk.join();
    shutdown(g_fd, SHUT_RDWR);
    rd.join();
    fprintf(stderr, "cyd: next %u, drawn %u, %u blob bytes, %u out-of-order\n", f.next(), drawn, f.blob_bytes, f.blob_errors);
    return 0;
}
}  // namespace cyd

// ================================================================ the Cardputer
static int leader_main(const std::vector<uint8_t> &rom, int frames)
{
    GlIO io = {lossy_write, now_ms, [](int ms) { sleep_ms(ms); }};
    GlLeader L(io);
    std::atomic<bool> rq{false};
    std::thread rd = reader([&](uint8_t t, const uint8_t *p, int n) { L.on_frame(t, p, n); }, rq, 64);
    struct Stop {   // however this ends, the reader goes first
        std::thread &t;
        std::atomic<bool> &q;
        ~Stop() { q = true; shutdown(g_fd, SHUT_RDWR); if (t.joinable()) t.join(); }
    } stop{rd, rq};
    gbcore_cart_t c = {};
    c.rom = rom.data();
    c.rom_size = (uint32_t)rom.size();
    gl_header_fix(rom.data(), c.rom_size, &c);
    uint32_t ram_size = gl_ram_bytes(c.hdr_type, c.hdr_ram);
    std::vector<uint8_t> ram(ram_size, 0xFF);
    c.ram = ram_size ? ram.data() : nullptr;
    c.ram_size = ram_size;
    const gbcore_t *core = (rom[0x143] & 0x80) ? &gbcore_cgb : &gbcore_dmg;
    gbcore_fb = g_fb;
    if (core->open(&c)) { fprintf(stderr, "open failed\n"); return 2; }
    uint32_t aacc = 0;
    int16_t snd[600];
    std::mt19937 rng(5);
    // the game has been running on its own for a bit before the CYD joins
    for (int i = 0; i < 90; i++) gl_step(core, 0, false, &aacc, snd);
    uint32_t frame = 90;
    int fails = 0;

    GlHelloR hr;
    if (!L.hello(3000, &hr)) { fprintf(stderr, "no hello\n"); return 3; }
    uint32_t crc = gl_crc32(0, rom.data(), (uint32_t)rom.size());
    uint32_t t0 = now_ms();
    if (L.rom_query((uint32_t)rom.size(), crc, 2000) != 1) {
        if (!L.send_rom(rom.data(), (uint32_t)rom.size(), crc, nullptr, nullptr)) { fprintf(stderr, "rom send failed\n"); return 4; }
    }
    uint32_t t_rom = now_ms() - t0;
    if (L.rom_query((uint32_t)rom.size(), crc, 2000) != 1) { fprintf(stderr, "rom not kept\n"); return 4; }
    GlOpen o = {};
    o.session = 0x1234;
    o.cgb_core = core == &gbcore_cgb;
    o.hdr_type = c.hdr_type; o.hdr_rom = c.hdr_rom; o.hdr_ram = c.hdr_ram; o.hdr_sum = c.hdr_sum;
    o.rom_size = (uint32_t)rom.size();
    o.rom_crc = crc;
    o.ram_size = ram_size;
    gbcore_region_t cr[GBCORE_MAX_REGIONS];
    core->regions(cr);
    o.core_struct = cr[0].n;
    o.apu_size = gbcore_apu_ctx_size();
    if (L.open(o, 2000) != 0) { fprintf(stderr, "open on the cyd failed\n"); return 5; }
    auto push = [&] {
        GlRegionW rw[8];
        GlRegion r[8];
        int n = gl_regions(core, ram.data(), ram_size, rw, 8);
        for (int i = 0; i < n; i++) { r[i].p = rw[i].p; r[i].n = rw[i].n; }
        for (int k = 0; k < 5; k++)
            if (L.push_state(frame, aacc, r, n)) return true;
        return false;
    };
    t0 = now_ms();
    if (!push()) { fprintf(stderr, "state push failed\n"); return 6; }
    uint32_t t_state = now_ms() - t0;

    uint8_t b = 0;
    int resyncs = 0, lost = 0;
    uint32_t last_hash_frame = 0, last_hash = 0;
    t0 = now_ms();
    for (int i = 0; i < frames; i++) {
        uint32_t f = frame + 1;
        if (rng() % 8 == 0) b = (uint8_t)(rng() & 0xFF);   // a random walk over the buttons
        L.input(f, b);
        gl_step(core, b, false, &aacc, snd);
        frame = f;
        if (f % GL_HASH_EVERY == 0) {
            last_hash_frame = f;
            last_hash = gl_hash(core, ram.data(), ram_size);
            L.own_hash(f, last_hash);
        }
        if (!L.wait_turn(f, 6, 1500)) { lost++; L.clear_desync(); if (!push()) fails++; resyncs++; continue; }
        if (L.desync()) {
            fprintf(stderr, "desync seen at frame %u: sending the console again\n", f);
            if (!push()) fails++;
            resyncs++;
        }
        if (i == frames / 3) {   // a save state loaded (here: a reset): the console jumps, so it goes across again
            core->reset();
            if (!push()) fails++;
        }
        if (i == frames * 2 / 3) sleep_ms(400);   // the pause menu
    }
    // the CYD catches up, then its last hash must be ours
    L.wait_turn(frame, 0, 3000);
    sleep_ms(200);
    GlDone d = L.last();
    uint32_t t_run = now_ms() - t0;
    bool same = d.hframe == last_hash_frame && d.hash == last_hash;
    printf("%s: rom %u KB in %u ms, console in %u ms, %d frames in %u ms; CYD at %u, hash %08x/%08x at %u: %s; "
           "resyncs %d (lost %d), resends %u, frames damaged %u, link %u KB\n",
           core->name, (unsigned)rom.size() / 1024, t_rom, t_state, frames, t_run, d.done, d.hash, last_hash,
           last_hash_frame, same ? "SAME" : "DIFFERENT", resyncs, lost, L.resends, g_dropped.load(), g_sent.load() / 1024);
    L.close();
    sleep_ms(100);
    core->close();
    return same && !fails && resyncs <= lost + (g_poison_wram ? 1 : 0) ? 0 : 1;
}

int main(int argc, char **argv)
{
    if (argc < 2) { fprintf(stderr, "lockstep <rom> [frames] [loss%%]\n"); return 1; }
    std::vector<uint8_t> rom = load(argv[1]);
    if (rom.size() < 0x150) { fprintf(stderr, "cannot read %s\n", argv[1]); return 1; }
    int frames = argc > 2 ? atoi(argv[2]) : 1200;
    if (argc > 3) g_loss = atof(argv[3]) / 100.0;
    if (argc > 4) g_poison_wram = (uint32_t)atoi(argv[4]);
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_STREAM, 0, sv)) return 1;
    pid_t pid = fork();
    if (pid == 0) {
        close(sv[0]);
        g_fd = sv[1];
        g_rng.seed(4321);
        gbcore_fb = g_fb;
        for (int i = 0; i < 12; i++) gbcore_dmg_pal[i] = (uint16_t)(i * 0x1111);
        _exit(cyd::run());
    }
    close(sv[1]);
    g_fd = sv[0];
    int r = leader_main(rom, frames);
    int st = 0;
    waitpid(pid, &st, 0);
    return r;
}
