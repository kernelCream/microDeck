// Cartridges are copied from the SD card into flash once (shared/cartstore: after this app in Home's
// "sd" slot, or a "romcache" partition when flashed on its own), then mapped into the address space: the
// emulator reads the ROM like memory, through the data cache, with no card traffic while playing.
//
// A quick signature (CRC of the first and last 4 KB plus the size) says which cartridge a file is
// without reading all of it; a small table in NVS turns that into the cartridge's full CRC-32, the name
// the store (and the CYD) know it by.
#include "romstore.h"
#include "cartstore.h"
#include "gl.h"
#include "esp_rom_crc.h"
#include "nvs.h"
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const char *TAG = "romstore";

namespace romstore {

static char s_err[96];
static uint32_t s_crc;
uint32_t crc() { return s_crc; }
static bool s_init, s_ok;
const char *error() { return s_err; }

struct Known { uint32_t sig, size, crc; };
static constexpr int KNOWN = 16;

static bool ready()
{
    if (!s_init) {
        s_init = true;
        s_ok = cartstore::init("romcache", nullptr);
    }
    return s_ok;
}

uint32_t capacity() { return ready() ? cartstore::capacity() : 0; }

static bool known_crc(uint32_t sig, uint32_t size, uint32_t *crc)
{
    Known k[KNOWN];
    size_t n = sizeof k;
    nvs_handle_t h;
    if (nvs_open("gbromsig", NVS_READONLY, &h) != ESP_OK) return false;
    bool ok = nvs_get_blob(h, "k", k, &n) == ESP_OK && n == sizeof k;
    nvs_close(h);
    if (!ok) return false;
    for (auto &e : k)
        if (e.sig == sig && e.size == size && e.crc) { *crc = e.crc; return true; }
    return false;
}

static void remember(uint32_t sig, uint32_t size, uint32_t crc)
{
    Known k[KNOWN] = {};
    size_t n = sizeof k;
    nvs_handle_t h;
    if (nvs_open("gbromsig", NVS_READWRITE, &h) != ESP_OK) return;
    if (nvs_get_blob(h, "k", k, &n) != ESP_OK || n != sizeof k) memset(k, 0, sizeof k);
    memmove(k + 1, k, sizeof k - sizeof k[0]);   // newest first; the oldest falls off
    k[0] = {sig, size, crc};
    nvs_set_blob(h, "k", k, sizeof k);
    nvs_commit(h);
    nvs_close(h);
}

static bool signature(FILE *f, uint32_t size, uint32_t *sig)
{
    uint8_t *b = (uint8_t *)malloc(4096);
    if (!b) return false;
    uint32_t n = size < 4096 ? size : 4096;
    bool ok = fseek(f, 0, SEEK_SET) == 0 && fread(b, 1, n, f) == n;
    uint32_t c = ok ? esp_rom_crc32_le(0, b, n) : 0;
    ok = ok && fseek(f, (long)(size - n), SEEK_SET) == 0 && fread(b, 1, n, f) == n;
    if (ok) c = esp_rom_crc32_le(c, b, n);
    c = esp_rom_crc32_le(c, (const uint8_t *)&size, 4);
    free(b);
    *sig = c ? c : 1;
    return ok;
}

void unmap() { cartstore::unmap(); }

const uint8_t *map(const char *path, progress_fn progress, void *user)
{
    unmap();
    s_err[0] = 0;
    if (!ready()) { snprintf(s_err, sizeof s_err, "no room in flash for cartridges"); return nullptr; }
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(s_err, sizeof s_err, "cannot open the ROM"); return nullptr; }
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    if (fsz < 0x150) { fclose(f); snprintf(s_err, sizeof s_err, "not a Game Boy ROM"); return nullptr; }
    const uint32_t size = (uint32_t)fsz;
    if (((size + 0xFFFF) & ~0xFFFFu) > cartstore::capacity()) {
        fclose(f);
        snprintf(s_err, sizeof s_err, "ROM too big (%u KB, room for %u KB)", (unsigned)(size / 1024), (unsigned)(cartstore::capacity() / 1024));
        return nullptr;
    }
    uint32_t sig, crc;
    if (!signature(f, size, &sig)) { fclose(f); snprintf(s_err, sizeof s_err, "card read error"); return nullptr; }
    if (known_crc(sig, size, &crc)) {
        if (progress) progress(0, 1, "Checking the cartridge", user);
        const uint8_t *p = cartstore::map(size, crc);
        if (p) { fclose(f); s_crc = crc; return p; }
    }
    // Copy it in (CRC as it goes), then map it.
    uint8_t *buf = (uint8_t *)malloc(16384);
    if (!buf) { fclose(f); snprintf(s_err, sizeof s_err, "out of memory"); return nullptr; }
    ESP_LOGI(TAG, "copying %s (%u KB) into flash (%s)", path, (unsigned)(size / 1024), cartstore::where());
    static progress_fn s_pf;
    static void *s_pu;
    static uint32_t s_total;
    s_pf = progress; s_pu = user; s_total = size;
    bool ok = cartstore::begin(size, 0, [](int pct) {
        if (s_pf) s_pf((uint32_t)pct * (s_total / 100), s_total * 2, "Preparing flash", s_pu);
    });
    fseek(f, 0, SEEK_SET);
    crc = 0;
    for (uint32_t a = 0; a < size && ok; a += 16384) {
        uint32_t n = size - a < 16384 ? size - a : 16384;
        if (progress && (a & 0xFFFF) == 0) progress(size + a, size * 2, "Copying cartridge", user);
        ok = fread(buf, 1, n, f) == n && cartstore::write(a, buf, n);
        if (ok) crc = gl_crc32(crc, buf, n);
    }
    free(buf);
    fclose(f);
    ok = ok && cartstore::end(size, crc);
    if (!ok) { snprintf(s_err, sizeof s_err, "copy to flash failed"); return nullptr; }
    remember(sig, size, crc);
    if (progress) progress(1, 1, "Done", user);
    const uint8_t *p = cartstore::map(size, crc);
    if (!p) snprintf(s_err, sizeof s_err, "cannot map the ROM");
    s_crc = crc;
    return p;
}

}  // namespace romstore
