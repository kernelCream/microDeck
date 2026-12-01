#pragma once
#include <Arduino.h>
#include <ArduinoJson.h>
#include <SD.h>
#include <vector>
#include "orders.h"

// SD card storage. Everything lives under /etsy/<shop id>/ so a different shop
// never mixes with old data. Without a card, tables fall back to a capped list
// in RAM and nothing survives a reboot.
namespace store {

bool begin();  // mount the card; safe to call again
bool hasSd();
String sdInfo();  // "29.7 GB, 1.2 MB used" or "no card"
String dir();     // /etsy/<shop id>

// Small JSON state files (sync cursors etc).
bool readJson(const String& name, JsonDocument& doc);
bool writeJson(const String& name, JsonDocument& doc);
void removeFile(const String& name);

// Full order cache for the detail view.
bool saveOrder(const Order& o);
bool loadOrder(uint64_t id, Order& o);

}  // namespace store

// Fixed-size records in a file on the SD card (or a RAM vector without one).
template <class T>
class Table {
public:
    void open(const String& name, size_t ramCap) {
        close();
        cap = ramCap;
        mem.clear();
        onSd = store::hasSd();
        path = onSd ? store::dir() + "/" + name : "";
        count = 0;
        if (onSd && SD.exists(path)) {
            File f = SD.open(path, FILE_READ);
            if (f) {
                count = f.size() / sizeof(T);
                f.close();
            }
        }
        invalidate();
    }

    size_t size() const { return count; }
    bool persistent() const { return onSd; }

    bool get(size_t i, T& out) {
        if (i >= count) return false;
        if (!onSd) {
            out = mem[i];
            return true;
        }
        for (int k = 0; k < CACHE; k++)
            if (cacheIdx[k] == i) {
                out = cache[k];
                return true;
            }
        if (!rf) rf = SD.open(path, FILE_READ);
        if (!rf || !rf.seek(i * sizeof(T)) || rf.read((uint8_t*)&out, sizeof(T)) != sizeof(T)) return false;
        cacheIdx[cacheNext] = i;
        cache[cacheNext] = out;
        cacheNext = (cacheNext + 1) % CACHE;
        return true;
    }

    bool set(size_t i, const T& v) {
        if (i >= count) return false;
        if (!onSd) {
            mem[i] = v;
            return true;
        }
        closeRead();
        File f = SD.open(path, "r+");
        bool ok = f && f.seek(i * sizeof(T)) && f.write((const uint8_t*)&v, sizeof(T)) == sizeof(T);
        if (f) f.close();
        invalidate();
        return ok;
    }

    bool append(const T& v) {
        if (!onSd) {
            if (mem.size() >= cap) return false;
            mem.push_back(v);
            count = mem.size();
            return true;
        }
        closeRead();
        File f = SD.open(path, FILE_APPEND);
        bool ok = f && f.write((const uint8_t*)&v, sizeof(T)) == sizeof(T);
        if (f) f.close();
        if (ok) count++;
        invalidate();
        return ok;
    }

    void clear() {
        closeRead();
        mem.clear();
        count = 0;
        if (onSd && SD.exists(path)) SD.remove(path);
        invalidate();
    }

    // Rebuild the table: add rows in their new order, then commit. Reading the
    // old rows with get() keeps working until commit. Rows are buffered and
    // appended in small batches, so no file stays open across network calls.
    bool beginRewrite() {
        building.clear();
        written = 0;
        if (!onSd) return true;
        File f = SD.open(path + ".tmp", FILE_WRITE);
        if (!f) Serial.println("SD: can't create " + path + ".tmp");
        bool ok = (bool)f;
        if (f) f.close();
        return ok;
    }
    bool rewriteAdd(const T& v) {
        if (!onSd) {
            if (building.size() >= cap) return false;
            building.push_back(v);
            return true;
        }
        building.push_back(v);
        return building.size() < FLUSH_ROWS || flushBuilding();
    }
    bool commitRewrite() {
        if (!onSd) {
            mem.swap(building);
            building.clear();
            count = mem.size();
            invalidate();
            return true;
        }
        if (!flushBuilding()) return false;
        closeRead();
        if (SD.exists(path)) SD.remove(path);
        bool ok = SD.rename(path + ".tmp", path);
        if (!ok) Serial.println("SD: rename to " + path + " failed");
        count = ok ? written : 0;
        invalidate();
        return ok;
    }
    void abortRewrite() {
        building.clear();
        if (onSd) SD.remove(path + ".tmp");
    }

    void close() { closeRead(); }

private:
    static const int CACHE = 8;
    static const size_t FLUSH_ROWS = 8;
    String path;
    bool onSd = false;
    size_t cap = 0;
    size_t count = 0;
    std::vector<T> mem, building;
    File rf;
    size_t written = 0;
    size_t cacheIdx[CACHE];
    T cache[CACHE];
    int cacheNext = 0;

    bool flushBuilding() {
        if (building.empty()) return true;
        File f = SD.open(path + ".tmp", FILE_APPEND);
        size_t bytes = building.size() * sizeof(T);
        size_t w = f ? f.write((const uint8_t*)building.data(), bytes) : 0;
        if (f) f.close();
        if (w != bytes) {
            Serial.printf("SD: write failed in %s.tmp after %u rows (wrote %u of %u)\n", path.c_str(),
                          (unsigned)written, (unsigned)w, (unsigned)bytes);
            return false;
        }
        written += building.size();
        building.clear();
        return true;
    }
    void closeRead() {
        if (rf) rf.close();
    }
    void invalidate() {
        for (int k = 0; k < CACHE; k++) cacheIdx[k] = SIZE_MAX;
    }
};
