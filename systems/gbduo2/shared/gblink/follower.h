// The CYD's end of the game link (see gl.h). on_frame runs on the task that reads the UART; the
// emulator's task takes each frame's buttons with take() and reports with report().
#pragma once
#include "gl.h"
#include <atomic>

struct GlRegionW {
    void *p;
    uint32_t n;
};

struct GlFollowerHooks {
    void (*write)(const uint8_t *p, int n);
    uint32_t (*ms)();
    void (*hello)(GlHelloR *out);   // fill panel_mhz, cache_kb, boot_id, free_kb
    int (*rom_have)(uint32_t size, uint32_t crc);
    // A cartridge is coming: make room (slow: call busy(pct) now and then). false: no room.
    bool (*rom_begin)(uint32_t size, uint32_t crc, void (*busy)(int pct));
    bool (*rom_write)(uint32_t off, const uint8_t *p, uint32_t n);
    bool (*rom_end)(uint32_t size, uint32_t crc);   // check what was written, keep it
    int (*open)(const GlOpen &o);                    // 0: running (paused until a state arrives)
    void (*close)();
    // A console copy is coming: stop the emulator between two frames, fill out[] with where its bytes go
    // (in order). Returns the number of regions, or -1 when the sizes do not add up to total.
    int (*state_begin)(uint32_t total, GlRegionW *out, int max);
    void (*state_end)(bool ok, uint32_t frame, uint32_t aacc);
    void (*cfg)(const GlCfg &c);
};

class GlFollower {
public:
    explicit GlFollower(const GlFollowerHooks &h) : h_(h) {}
    void on_frame(uint8_t type, const uint8_t *p, int n);
    void tick();   // from the reader, often: keep-alive reports while the emulator waits

    // emulator task
    bool take(uint32_t *frame, uint8_t *buttons);   // the next frame's buttons, if they are here
    int pending() const;                            // frames whose buttons are here, from the next one
    void report(GlDone d);                          // after a frame (fills session / next_need)
    uint16_t session() const { return session_; }
    bool running() const { return session_ != 0 && state_ok_; }
    uint32_t next() const { return next_.load(); }
    void set_paused(bool p) { paused_ = p; }

    uint32_t blob_bytes = 0, blob_errors = 0;

private:
    void send(uint8_t type, const void *p, int n);
    void ack(uint8_t kind, uint8_t st, uint32_t off);
    static void busy_cb(int pct);
    static GlFollower *s_self;

    GlFollowerHooks h_;
    // the blob coming in
    uint8_t kind_ = 0, result_ = 0;   // result_: GL_ACK_DONE / FAIL once END was answered
    uint32_t total_ = 0, crc_ = 0, rx_off_ = 0, rx_crc_ = 0, frame_ = 0, aacc_ = 0, acked_ = 0, t_ack_ = 0;
    GlRegionW reg_[8];
    int nreg_ = 0;
    bool blob_on_ = false;
    // the session
    volatile uint16_t session_ = 0;
    volatile bool state_ok_ = false, paused_ = false;
    std::atomic<uint32_t> next_{1};
    std::atomic<uint32_t> slot_f_[GL_RING] = {};
    uint8_t slot_b_[GL_RING] = {};
    GlDone last_ = {};
    std::atomic<uint32_t> t_report_{0};
};
