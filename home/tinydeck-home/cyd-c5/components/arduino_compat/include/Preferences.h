// Arduino's Preferences on NVS (the calls the CYD sources use).
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "nvs.h"

class Preferences {
public:
    bool begin(const char *ns, bool readonly = false)
    {
        end();
        _ok = nvs_open(ns, readonly ? NVS_READONLY : NVS_READWRITE, &_h) == ESP_OK;
        _ro = readonly;
        return _ok;
    }
    void end()
    {
        if (!_ok) return;
        if (!_ro) nvs_commit(_h);
        nvs_close(_h);
        _ok = false;
    }
    uint32_t getUInt(const char *k, uint32_t def = 0)
    {
        uint32_t v;
        return _ok && nvs_get_u32(_h, k, &v) == ESP_OK ? v : def;
    }
    size_t putUInt(const char *k, uint32_t v) { return _ok && nvs_set_u32(_h, k, v) == ESP_OK ? 4 : 0; }
    size_t getBytes(const char *k, void *buf, size_t len)
    {
        size_t n = len;
        if (!_ok || nvs_get_blob(_h, k, buf, &n) != ESP_OK) return 0;
        return n;
    }
    size_t putBytes(const char *k, const void *buf, size_t len) { return _ok && nvs_set_blob(_h, k, buf, len) == ESP_OK ? len : 0; }

private:
    nvs_handle_t _h = 0;
    bool _ok = false, _ro = true;
};
