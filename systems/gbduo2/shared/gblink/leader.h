// The Cardputer's end of the game link (see gl.h). Blocking calls (hello, rom, open, push_state) are for
// the UI task with the emulator paused; input / wait_turn / own_hash run on the emulator's task once a
// frame; on_frame is fed by whatever reads the UART. All of it is plain C++, so the PC tests run it too.
#pragma once
#include "gl.h"
#include <atomic>

struct GlIO {
    void (*write)(const uint8_t *p, int n);   // a whole frame at once
    uint32_t (*ms)();
    void (*idle)(int ms);                     // wait (the reader keeps feeding on_frame meanwhile)
};

struct GlRegion {
    const void *p;
    uint32_t n;
};

class GlLeader {
public:
    explicit GlLeader(const GlIO &io) : io_(io) {}
    void on_frame(uint8_t type, const uint8_t *p, int n);

    bool hello(int timeout_ms, GlHelloR *out);
    int rom_query(uint32_t size, uint32_t crc, int timeout_ms);   // 1 has it, 0 needs it, -1 no answer
    typedef void (*progress_fn)(uint32_t done, uint32_t total, bool preparing, void *user);
    bool send_rom(const uint8_t *rom, uint32_t size, uint32_t crc, progress_fn progress, void *user);
    int open(const GlOpen &o, int timeout_ms);                    // 0 ok, >0 the CYD's reason, -1 no answer
    bool push_state(uint32_t frame, uint32_t aacc, const GlRegion *r, int n);
    void cfg(const GlCfg &c);
    void close();

    // per frame (emulator task)
    void start_frames(uint32_t frame);   // after push_state: the next input is frame + 1
    void input(uint32_t frame, uint8_t buttons);
    // Waits until the CYD is at most max_lead frames behind `frame`. false: it stopped answering.
    bool wait_turn(uint32_t frame, int max_lead, int timeout_ms);
    void own_hash(uint32_t frame, uint32_t h);

    uint32_t done() const { return done_.load(); }
    bool desync() const { return desync_.load(); }
    void clear_desync() { desync_ = false; }
    uint32_t heard_ms() const { return heard_.load(); }
    uint16_t session() const { return session_; }
    GlDone last() const { return last_; }
    uint32_t resyncs = 0, resends = 0;

private:
    bool send_blob(uint8_t kind, uint32_t total, uint32_t crc, uint32_t frame, uint32_t aacc, const GlRegion *r,
                   int n, progress_fn progress, void *user);
    void send(uint8_t type, const void *p, int n);
    void send_inputs(uint32_t first, int n);

    GlIO io_;
    // filled by on_frame
    std::atomic<uint32_t> heard_{0};
    std::atomic<bool> hello_{false}, rom_r_{false}, open_r_{false};
    std::atomic<uint8_t> rom_have_{0}, open_res_{0};
    std::atomic<uint32_t> ack_off_{0}, ack_seq_{0};
    std::atomic<uint8_t> ack_kind_{0}, ack_st_{0};
    std::atomic<uint32_t> done_{0}, need_{0}, done_seq_{0};
    std::atomic<bool> desync_{false};
    GlHelloR hello_r_ = {};
    GlDone last_ = {};
    uint16_t session_ = 0;
    // buttons sent, by frame
    uint8_t hist_[GL_RING] = {};
    uint32_t first_ = 1, newest_ = 0;
    // own hashes (emulator task) and the CYD's (reader), by frame / GL_HASH_EVERY: whichever comes second
    // compares
    std::atomic<uint32_t> hash_f_[8] = {}, fh_f_[8] = {};
    volatile uint32_t hash_v_[8] = {}, fh_v_[8] = {};
    uint32_t last_resend_ = 0;
};
