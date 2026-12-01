#include "cartstore.h"
#include "gl.h"
#include "esp_partition.h"
#include "esp_ota_ops.h"
#include "esp_flash.h"
#include "spi_flash_mmap.h"
#include "nvs.h"
#include "esp_log.h"
#include <string.h>
#include <stdio.h>

static const char *TAG = "cart";

namespace cartstore {
namespace {

constexpr uint32_t ALIGN = 0x10000;   // the MMU's page: a mapping starts on one
constexpr int MAX = 8;
constexpr uint32_t VERSION = 2;

struct Entry { uint32_t off, size, crc, lru; };
struct Catalog { uint32_t version, base, cap, clock; Entry e[MAX]; };

uint32_t s_base, s_cap;               // flash addresses
Catalog s_cat;
int s_writing = -1;
uint32_t s_ok_crc, s_ok_size;         // checked this session
spi_flash_mmap_handle_t s_map;
bool s_mapped;
char s_where[64];

uint32_t align_up(uint32_t v) { return (v + ALIGN - 1) & ~(ALIGN - 1); }

// the length of the app image at the start of partition p
uint32_t image_len(const esp_partition_t *p)
{
    uint8_t h[24];
    if (esp_partition_read(p, 0, h, sizeof h) != ESP_OK || h[0] != 0xE9) return 0;
    uint32_t off = 24;
    for (int i = 0; i < h[1]; i++) {
        uint32_t seg[2];
        if (esp_partition_read(p, off, seg, 8) != ESP_OK) return 0;
        off += 8 + seg[1];
        if (off > p->size) return 0;
    }
    off = ((off + 1) + 15) & ~15u;   // the checksum byte, padded to 16
    if (h[23] == 1) off += 32;       // SHA-256 appended
    return off;
}

void load()
{
    memset(&s_cat, 0, sizeof s_cat);
    nvs_handle_t h;
    if (nvs_open("gbcart", NVS_READONLY, &h) != ESP_OK) return;
    size_t n = sizeof s_cat;
    if (nvs_get_blob(h, "cat", &s_cat, &n) != ESP_OK || n != sizeof s_cat || s_cat.version != VERSION ||
        s_cat.base != s_base || s_cat.cap != s_cap)
        memset(&s_cat, 0, sizeof s_cat);   // another layout (a bigger build moved the start): start over
    nvs_close(h);
}

void save()
{
    s_cat.version = VERSION;
    s_cat.base = s_base;
    s_cat.cap = s_cap;
    nvs_handle_t h;
    if (nvs_open("gbcart", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "cat", &s_cat, sizeof s_cat);
    nvs_commit(h);
    nvs_close(h);
}

int find(uint32_t size, uint32_t crc)
{
    for (int i = 0; i < MAX; i++)
        if (s_cat.e[i].size == size && s_cat.e[i].crc == crc && size) return i;
    return -1;
}

int place(uint32_t need)
{
    for (;;) {
        Entry *used[MAX];
        int n = 0;
        for (auto &e : s_cat.e)
            if (e.size) used[n++] = &e;
        for (int i = 1; i < n; i++)
            for (int j = i; j > 0 && used[j - 1]->off > used[j]->off; j--) { Entry *t = used[j]; used[j] = used[j - 1]; used[j - 1] = t; }
        uint32_t at = 0;
        int64_t found = -1;
        for (int i = 0; i <= n; i++) {
            uint32_t end = i < n ? used[i]->off : s_cap;
            if (end >= at && end - at >= need) { found = at; break; }
            if (i < n) at = used[i]->off + align_up(used[i]->size);
        }
        int slot = -1;
        for (int i = 0; i < MAX; i++)
            if (!s_cat.e[i].size) { slot = i; break; }
        if (found >= 0 && slot >= 0) {
            s_cat.e[slot].off = (uint32_t)found;
            return slot;
        }
        Entry *lru = nullptr;
        for (int i = 0; i < n; i++)
            if (!lru || used[i]->lru < lru->lru) lru = used[i];
        if (!lru) return -1;
        memset(lru, 0, sizeof *lru);
    }
}

// the whole cartridge read back through the cache, as the emulator will see it
bool intact(const Entry &e)
{
    const void *ptr = nullptr;
    spi_flash_mmap_handle_t h;
    if (spi_flash_mmap(s_base + e.off, align_up(e.size), SPI_FLASH_MMAP_DATA, &ptr, &h) != ESP_OK) return false;
    uint32_t c = gl_crc32(0, ptr, e.size);
    spi_flash_munmap(h);
    return c == e.crc;
}

}  // namespace

bool init(const char *own_partition, const char *follow_partition)
{
    s_base = s_cap = 0;
    const esp_partition_t *own = own_partition ? esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, own_partition) : nullptr;
    const esp_partition_t *run = esp_ota_get_running_partition();
    const esp_partition_t *next = follow_partition ? esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_ANY, follow_partition) : nullptr;
    if (own) {   // flashed on its own: a partition of its own
        s_base = own->address;
        s_cap = own->size;
        snprintf(s_where, sizeof s_where, "partition %s", own_partition);
    } else if (run && run->type == ESP_PARTITION_TYPE_APP && run->subtype != ESP_PARTITION_SUBTYPE_APP_FACTORY) {
        uint32_t len = image_len(run);
        if (!len) return false;
        s_base = align_up(run->address + len);
        uint32_t end = run->address + run->size;
        if (next && next->address == end) end += next->size;   // the slot runs on into the cartridge partition
        s_cap = end > s_base ? end - s_base : 0;
        snprintf(s_where, sizeof s_where, "after the app in %s%s", run->label, next && next->address == run->address + run->size ? " + " : "");
        if (next && next->address == run->address + run->size) strncat(s_where, next->label, sizeof s_where - strlen(s_where) - 1);
    }
    load();
    ESP_LOGI(TAG, "cartridges at 0x%x, %u KB (%s)", (unsigned)s_base, (unsigned)(s_cap / 1024), s_where);
    return s_cap > 0;
}

uint32_t capacity() { return s_cap; }
const char *where() { return s_where; }

bool have(uint32_t size, uint32_t crc)
{
    int i = find(size, crc);
    if (i < 0) return false;
    if (s_ok_size == size && s_ok_crc == crc) return true;
    unmap();   // (the check maps it on its own)
    if (!intact(s_cat.e[i])) {
        ESP_LOGW(TAG, "cartridge %08x was written over: copying it again", (unsigned)crc);
        memset(&s_cat.e[i], 0, sizeof(Entry));
        save();
        return false;
    }
    s_ok_size = size;
    s_ok_crc = crc;
    return true;
}

bool begin(uint32_t size, uint32_t crc, void (*busy)(int pct))
{
    unmap();
    s_writing = -1;
    s_ok_size = s_ok_crc = 0;
    const uint32_t asize = align_up(size);
    if (!s_cap || !size || asize > s_cap) return false;
    int old = find(size, crc);
    if (old >= 0) memset(&s_cat.e[old], 0, sizeof(Entry));
    int slot = place(asize);
    if (slot < 0) return false;
    const uint32_t off = s_cat.e[slot].off;
    for (auto &e : s_cat.e)
        if (e.size && &e != &s_cat.e[slot] && e.off < off + asize && off < e.off + align_up(e.size)) memset(&e, 0, sizeof e);
    s_cat.e[slot].size = 0;   // not trusted until end()
    s_cat.e[slot].crc = 0;
    save();
    for (uint32_t a = 0; a < asize; a += ALIGN) {
        if (busy) busy((int)((uint64_t)a * 100 / asize));   // every 64 KB: a slow chip still answers in time
        if (esp_flash_erase_region(nullptr, s_base + off + a, ALIGN) != ESP_OK) return false;
    }
    if (busy) busy(100);
    s_writing = slot;
    return true;
}

bool write(uint32_t o, const uint8_t *p, uint32_t n)
{
    if (s_writing < 0) return false;
    return esp_flash_write(nullptr, p, s_base + s_cat.e[s_writing].off + o, n) == ESP_OK;
}

bool end(uint32_t size, uint32_t crc)
{
    if (s_writing < 0) return false;
    Entry &e = s_cat.e[s_writing];
    s_writing = -1;
    e.size = size;
    e.crc = crc;
    if (!intact(e)) {
        memset(&e, 0, sizeof e);
        save();
        return false;
    }
    e.lru = ++s_cat.clock;
    save();
    s_ok_size = size;
    s_ok_crc = crc;
    return true;
}

const uint8_t *map(uint32_t size, uint32_t crc)
{
    unmap();
    if (!have(size, crc)) return nullptr;
    int i = find(size, crc);
    const void *ptr = nullptr;
    if (spi_flash_mmap(s_base + s_cat.e[i].off, align_up(size), SPI_FLASH_MMAP_DATA, &ptr, &s_map) != ESP_OK) return nullptr;
    s_mapped = true;
    s_cat.e[i].lru = ++s_cat.clock;
    save();
    return (const uint8_t *)ptr;
}

void unmap()
{
    if (s_mapped) spi_flash_munmap(s_map);
    s_mapped = false;
}

}  // namespace cartstore
