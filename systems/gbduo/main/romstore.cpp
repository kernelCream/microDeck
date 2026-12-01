// Cartridges are copied from the SD card into the 6 MB "romcache" flash partition once, then mapped
// into the address space: the emulator reads the ROM like memory, through the 64 KB data cache, with no
// card traffic while playing. Several cartridges stay cached at once (a small catalog in NVS), so going
// back to a recent game starts at once; the least recently played one makes room when it is full.
#include "romstore.h"
#include "esp_partition.h"
#include "esp_rom_crc.h"
#include "nvs.h"
#include "esp_log.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <algorithm>

static const char *TAG = "romstore";

namespace romstore {

static const uint32_t ALIGN = 0x10000;   // MMU page
static const int MAX_ENTRIES = 16;
static const uint32_t CAT_VERSION = 2;

struct Entry {
    uint32_t off, size, sig, lru;
};
struct Catalog {
    uint32_t version, clock;
    Entry e[MAX_ENTRIES];
};

static const esp_partition_t *s_part;
static esp_partition_mmap_handle_t s_map;
static bool s_mapped;
static Catalog s_cat;
static char s_err[96];

const char *error() { return s_err; }

static const esp_partition_t *part()
{
    if (!s_part) s_part = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, (esp_partition_subtype_t)0x40, "romcache");
    return s_part;
}

uint32_t capacity() { return part() ? part()->size : 0; }

static void cat_load()
{
    memset(&s_cat, 0, sizeof s_cat);
    nvs_handle_t h;
    if (nvs_open("romcache", NVS_READONLY, &h) != ESP_OK) return;
    size_t n = sizeof s_cat;
    if (nvs_get_blob(h, "cat", &s_cat, &n) != ESP_OK || n != sizeof s_cat || s_cat.version != CAT_VERSION)
        memset(&s_cat, 0, sizeof s_cat);
    nvs_close(h);
}

static void cat_save()
{
    s_cat.version = CAT_VERSION;
    nvs_handle_t h;
    if (nvs_open("romcache", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "cat", &s_cat, sizeof s_cat);
    nvs_commit(h);
    nvs_close(h);
}

static uint32_t align_up(uint32_t v) { return (v + ALIGN - 1) & ~(ALIGN - 1); }

// Signature: CRC of the first and last 4 KB plus the size. Cheap to read from the card, and a
// different dump of the same game (another revision, a translation) differs in one or the other.
static bool signature(FILE *f, uint32_t size, uint32_t *sig, uint8_t *head4k)
{
    uint8_t *tail = (uint8_t *)malloc(4096);
    if (!tail) return false;
    uint32_t hn = size < 4096 ? size : 4096;
    bool ok = fseek(f, 0, SEEK_SET) == 0 && fread(head4k, 1, hn, f) == hn;
    uint32_t tn = hn;
    ok = ok && fseek(f, (long)(size - tn), SEEK_SET) == 0 && fread(tail, 1, tn, f) == tn;
    uint32_t c = esp_rom_crc32_le(0, head4k, hn);
    c = esp_rom_crc32_le(c, tail, tn);
    c = esp_rom_crc32_le(c, (const uint8_t *)&size, 4);
    free(tail);
    *sig = c ? c : 1;
    return ok;
}

// First fit in the partition; evicts the least recently used cartridge until the range fits.
static int place(uint32_t need)
{
    const uint32_t cap = capacity();
    for (;;) {
        Entry *used[MAX_ENTRIES];
        int n = 0;
        for (auto &e : s_cat.e)
            if (e.sig) used[n++] = &e;
        std::sort(used, used + n, [](Entry *a, Entry *b) { return a->off < b->off; });
        uint32_t at = 0;
        int64_t found = -1;
        for (int i = 0; i <= n; i++) {
            uint32_t end = i < n ? used[i]->off : cap;
            if (end >= at && end - at >= need) { found = at; break; }
            if (i < n) at = used[i]->off + align_up(used[i]->size);
        }
        int slot = -1;
        for (int i = 0; i < MAX_ENTRIES; i++)
            if (!s_cat.e[i].sig) { slot = i; break; }
        if (found >= 0 && slot >= 0) {
            s_cat.e[slot].off = (uint32_t)found;
            return slot;
        }
        // Make room: drop the least recently used.
        Entry *lru = nullptr;
        for (int i = 0; i < n; i++)
            if (!lru || used[i]->lru < lru->lru) lru = used[i];
        if (!lru) return -1;
        ESP_LOGI(TAG, "evicting cartridge at 0x%x", (unsigned)lru->off);
        memset(lru, 0, sizeof *lru);
    }
}

void unmap()
{
    if (s_mapped) esp_partition_munmap(s_map);
    s_mapped = false;
}

const uint8_t *map(const char *path, progress_fn progress, void *user)
{
    unmap();
    s_err[0] = 0;
    if (!part()) { snprintf(s_err, sizeof s_err, "no romcache partition"); return nullptr; }
    FILE *f = fopen(path, "rb");
    if (!f) { snprintf(s_err, sizeof s_err, "cannot open the ROM"); return nullptr; }
    fseek(f, 0, SEEK_END);
    long fsz = ftell(f);
    if (fsz < 0x150) { fclose(f); snprintf(s_err, sizeof s_err, "not a Game Boy ROM"); return nullptr; }
    const uint32_t size = (uint32_t)fsz;
    const uint32_t asize = align_up(size);
    if (asize > capacity()) {
        fclose(f);
        snprintf(s_err, sizeof s_err, "ROM too big (%u KB, max %u KB)", (unsigned)(size / 1024), (unsigned)(capacity() / 1024));
        return nullptr;
    }
    uint8_t *buf = (uint8_t *)malloc(16384);
    if (!buf) { fclose(f); snprintf(s_err, sizeof s_err, "out of memory"); return nullptr; }
    uint32_t sig;
    if (!signature(f, size, &sig, buf)) {
        free(buf); fclose(f);
        snprintf(s_err, sizeof s_err, "card read error");
        return nullptr;
    }
    cat_load();
    int slot = -1;
    for (int i = 0; i < MAX_ENTRIES; i++)
        if (s_cat.e[i].sig == sig && s_cat.e[i].size == size) slot = i;

    // Already cached: check its first 4 KB against the card before trusting it.
    if (slot >= 0) {
        uint8_t *chk = buf + 8192;
        uint32_t n = size < 4096 ? size : 4096;
        if (esp_partition_read(part(), s_cat.e[slot].off, chk, n) != ESP_OK || memcmp(chk, buf, n) != 0) {
            ESP_LOGW(TAG, "cached copy differs, copying again");
            memset(&s_cat.e[slot], 0, sizeof(Entry));
            slot = -1;
        }
    }
    if (slot < 0) {
        slot = place(asize);
        if (slot < 0) { free(buf); fclose(f); snprintf(s_err, sizeof s_err, "ROM cache full"); return nullptr; }
        const uint32_t off = s_cat.e[slot].off;
        // The catalog forgets the range before it is overwritten: a copy cut short is never trusted.
        for (auto &e : s_cat.e)
            if (e.sig && &e != &s_cat.e[slot] && e.off < off + asize && off < e.off + align_up(e.size))
                memset(&e, 0, sizeof e);
        s_cat.e[slot].sig = 0;
        cat_save();
        ESP_LOGI(TAG, "copying %s (%u KB) to flash at 0x%x", path, (unsigned)(size / 1024), (unsigned)off);
        bool ok = true;
        for (uint32_t a = 0; a < asize && ok; a += ALIGN) {
            if (progress) progress(a, asize * 2, "Preparing flash", user);
            ok = esp_partition_erase_range(part(), off + a, ALIGN) == ESP_OK;
        }
        fseek(f, 0, SEEK_SET);
        for (uint32_t a = 0; a < size && ok; a += 16384) {
            uint32_t n = size - a < 16384 ? size - a : 16384;
            if (progress && (a & 0xFFFF) == 0) progress(asize + a, asize * 2, "Copying cartridge", user);
            ok = fread(buf, 1, n, f) == n && esp_partition_write(part(), off + a, buf, n) == ESP_OK;
        }
        if (!ok) {
            free(buf); fclose(f);
            snprintf(s_err, sizeof s_err, "copy to flash failed");
            return nullptr;
        }
        s_cat.e[slot].size = size;
        s_cat.e[slot].sig = sig;
        if (progress) progress(1, 1, "Done", user);
    }
    free(buf);
    fclose(f);
    s_cat.e[slot].lru = ++s_cat.clock;
    cat_save();

    const void *ptr = nullptr;
    if (esp_partition_mmap(part(), s_cat.e[slot].off, asize, ESP_PARTITION_MMAP_DATA, &ptr, &s_map) != ESP_OK) {
        snprintf(s_err, sizeof s_err, "cannot map the ROM");
        return nullptr;
    }
    s_mapped = true;
    return (const uint8_t *)ptr;
}

}  // namespace romstore
