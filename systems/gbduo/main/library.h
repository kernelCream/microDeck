#pragma once
#include <stdint.h>
#include <stddef.h>

struct RomInfo {
    char title[17];
    uint8_t cgb;          // 0x80 = Color-enhanced, 0xC0 = Color only
    bool sgb;
    uint8_t type, rom_code, ram_code, licensee, version, hdr_sum, title_hash;
    bool hdr_ok, logo_ok;
    uint32_t size;
};

namespace library {
int scan();
int count();
void free_all();
const char *name(int i);
void path(int i, char *out, size_t n);
int find(const char *path);
bool ext_gbc(int i);
void base_name(const char *path, char *out, size_t n);
bool read_info(const char *path, RomInfo *out);
const char *cart_name(uint8_t type);
bool has_battery(uint8_t type);
bool has_rtc(uint8_t type);
bool supported(uint8_t type);
uint32_t ram_bytes(uint8_t type, uint8_t code);
bool file_exists(const char *path);
}
