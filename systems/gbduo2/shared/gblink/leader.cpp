#include "leader.h"
#ifdef GL_DEBUG
#include <stdio.h>
#define GLD(...) fprintf(stderr, __VA_ARGS__)
#else
#define GLD(...)
#endif

static inline uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }
static inline void wr32(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24); }

// Each caller its own buffer: the emulator's task (buttons) and the UI task (probes) may send at once.
void GlLeader::send(uint8_t type, const void *p, int n)
{
    uint8_t b[8 + GL_MAXPAY];
    if (n > GL_MAXPAY) return;
    io_.write(b, gl_frame(b, GL_SYNC1, type, p, n));
}

void GlLeader::on_frame(uint8_t type, const uint8_t *p, int n)
{
    heard_ = io_.ms();
    switch (type) {
        case GL_HELLO_R:
            if (n >= (int)sizeof(GlHelloR)) {
                memcpy(&hello_r_, p, sizeof hello_r_);
                hello_ = true;
            }
            break;
        case GL_ROM_R:
            if (n >= 1) { rom_have_ = p[0]; rom_r_ = true; }
            break;
        case GL_ACK:
            if (n >= (int)sizeof(GlAck)) {
                GlAck a;
                memcpy(&a, p, sizeof a);
                ack_kind_ = a.kind;
                ack_st_ = a.st;
                ack_off_ = a.off;
                ack_seq_++;
            }
            break;
        case GL_OPEN_R:
            if (n >= 1) { open_res_ = p[0]; open_r_ = true; }
            break;
        case GL_DONE:
            if (n >= (int)sizeof(GlDone)) {
                GlDone d;
                memcpy(&d, p, sizeof d);
                last_ = d;
                need_ = d.next_need;
                done_ = d.done;
                done_seq_++;
                if (session_ && (d.session != session_ || (d.flags & GL_DONE_NOSESSION))) desync_ = true;
                if (d.hframe) {
                    int i = (d.hframe / GL_HASH_EVERY) & 7;
                    if (hash_f_[i] == d.hframe && hash_v_[i] != d.hash) desync_ = true;
                    fh_v_[i] = d.hash;
                    fh_f_[i].store(d.hframe, std::memory_order_release);
                }
            }
            break;
        default: break;
    }
}

bool GlLeader::hello(int timeout_ms, GlHelloR *out)
{
    hello_ = false;
    uint32_t t0 = io_.ms(), last = 0;
    while (!hello_) {
        uint32_t now = io_.ms();
        if (now - t0 > (uint32_t)timeout_ms) return false;
        if (!last || now - last >= 100) { send(GL_HELLO, nullptr, 0); last = now; }
        io_.idle(2);
    }
    if (out) *out = hello_r_;
    return true;
}

int GlLeader::rom_query(uint32_t size, uint32_t crc, int timeout_ms)
{
    GlRomId id = {size, crc};
    rom_r_ = false;
    uint32_t t0 = io_.ms(), last = 0;
    while (!rom_r_) {
        uint32_t now = io_.ms();
        if (now - t0 > (uint32_t)timeout_ms) return -1;
        if (!last || now - last >= 200) { send(GL_ROM_QUERY, &id, sizeof id); last = now; }
        io_.idle(2);
    }
    return rom_have_ ? 1 : 0;
}

// The bytes [off, off + len) of the regions laid end to end.
static void copy_out(const GlRegion *r, int n, uint32_t off, uint8_t *dst, uint32_t len)
{
    for (int i = 0; i < n && len; i++) {
        if (off >= r[i].n) { off -= r[i].n; continue; }
        uint32_t k = r[i].n - off < len ? r[i].n - off : len;
        memcpy(dst, (const uint8_t *)r[i].p + off, k);
        dst += k;
        len -= k;
        off = 0;
    }
}

bool GlLeader::send_blob(uint8_t kind, uint32_t total, uint32_t crc, uint32_t frame, uint32_t aacc, const GlRegion *r,
                         int n, progress_fn progress, void *user)
{
    GlBlobBegin b = {kind, total, crc, frame, aacc};
    // BEGIN, until the CYD is ready (erasing flash for a cartridge reports BUSY with its progress)
    uint32_t seq = ack_seq_;
    uint32_t t_ack = io_.ms(), t_send = 0;
    for (;;) {
        uint32_t now = io_.ms();
        if (ack_seq_ != seq && ack_kind_ == kind) {
            seq = ack_seq_;
            t_ack = now;
            uint8_t st = ack_st_;
            if (st == GL_ACK_FAIL) { GLD("blob %d: BEGIN refused\n", kind); return false; }
            if (st == GL_ACK_OK && ack_off_ == 0) break;
            if (st == GL_ACK_BUSY && progress) progress(ack_off_, 100, true, user);
        }
        if (now - t_ack > 3000) { GLD("blob %d: no answer to BEGIN\n", kind); return false; }
        if (!t_send || now - t_send > 400) { send(GL_BLOB_BEGIN, &b, sizeof b); t_send = now; }
        io_.idle(2);
    }
    // DATA, a window at a time; no progress for a while sends again from the last byte acknowledged
    uint8_t pkt[5 + GL_CHUNK];
    uint32_t next = 0, acked = 0, t_prog = io_.ms(), t_report = 0, t_rewind = 0;
    seq = ack_seq_;
    int stalls = 0;
    while (acked < total) {
        while (next < total && next - acked < GL_WINDOW) {
            uint32_t k = total - next < GL_CHUNK ? total - next : GL_CHUNK;
            pkt[0] = kind;
            wr32(pkt + 1, next);
            copy_out(r, n, next, pkt + 5, k);
            send(GL_BLOB_DATA, pkt, 5 + (int)k);
            next += k;
        }
        io_.idle(1);
        uint32_t now = io_.ms();
        if (ack_kind_ == kind && ack_seq_ != seq) {
            seq = ack_seq_;
            if (ack_st_ == GL_ACK_FAIL) { GLD("blob %d: FAIL during data at %u\n", kind, (unsigned)acked); return false; }
            uint32_t a = ack_off_;
            if (ack_st_ == GL_ACK_OK && a > acked && a <= total) {
                acked = a;
                t_prog = now;
                stalls = 0;
                if (next < acked) next = acked;
            } else if (ack_st_ == GL_ACK_OK && a == acked && next > acked && now - t_rewind > 40) {
                // the CYD saw a gap (it says where it is again): send from there now, not after the timeout
                next = acked;
                t_rewind = now;
                resends++;
            }
        }
        if (now - t_prog > 150) {
            if (++stalls > 25) { GLD("blob %d: stalled at %u of %u\n", kind, (unsigned)acked, (unsigned)total); return false; }
            next = acked;   // go back: something was lost
            t_prog = now;
            resends++;
        }
        if (progress && now - t_report > 100) { progress(acked, total, false, user); t_report = now; }
    }
    if (progress) progress(total, total, false, user);
    // END: the CYD checks the whole thing
    seq = ack_seq_;
    for (int tries = 0; tries < 12; tries++) {
        send(GL_BLOB_END, &kind, 1);
        uint32_t t0 = io_.ms();
        while (io_.ms() - t0 < 300) {
            if (ack_seq_ != seq && ack_kind_ == kind) {
                seq = ack_seq_;
                if (ack_st_ == GL_ACK_DONE) return true;
                if (ack_st_ == GL_ACK_FAIL) { GLD("blob %d: END refused (check failed)\n", kind); return false; }
            }
            io_.idle(2);
        }
    }
    GLD("blob %d: no answer to END\n", kind);
    return false;
}

bool GlLeader::send_rom(const uint8_t *rom, uint32_t size, uint32_t crc, progress_fn progress, void *user)
{
    GlRegion r = {rom, size};
    return send_blob(GL_KIND_ROM, size, crc, 0, 0, &r, 1, progress, user);
}

int GlLeader::open(const GlOpen &o, int timeout_ms)
{
    open_r_ = false;
    uint32_t t0 = io_.ms(), last = 0;
    while (!open_r_) {
        uint32_t now = io_.ms();
        if (now - t0 > (uint32_t)timeout_ms) return -1;
        if (!last || now - last >= 300) { send(GL_OPEN, &o, sizeof o); last = now; }
        io_.idle(2);
    }
    if (open_res_ == 0) session_ = o.session;
    return open_res_;
}

bool GlLeader::push_state(uint32_t frame, uint32_t aacc, const GlRegion *r, int n)
{
    uint32_t total = 0, crc = 0;
    for (int i = 0; i < n; i++) {
        total += r[i].n;
        crc = gl_crc32(crc, r[i].p, r[i].n);
    }
    desync_ = false;
    if (!send_blob(GL_KIND_STATE, total, crc, frame, aacc, r, n, nullptr, nullptr)) return false;
    start_frames(frame);
    resyncs++;
    return true;
}

void GlLeader::start_frames(uint32_t frame)
{
    first_ = frame + 1;
    newest_ = frame;
    done_ = frame;
    need_ = frame + 1;
    for (int i = 0; i < 8; i++) { hash_f_[i] = 0; fh_f_[i] = 0; }
    desync_ = false;
}

void GlLeader::cfg(const GlCfg &c) { send(GL_CFG, &c, sizeof c); }

void GlLeader::close()
{
    send(GL_CLOSE, nullptr, 0);
    send(GL_CLOSE, nullptr, 0);
    session_ = 0;
}

void GlLeader::send_inputs(uint32_t first, int n)
{
    uint8_t p[5 + 64];
    if (n > 64) n = 64;
    if (n <= 0) return;
    wr32(p, first);
    p[4] = (uint8_t)n;
    for (int i = 0; i < n; i++) p[5 + i] = hist_[(first + i) & (GL_RING - 1)];
    send(GL_INPUT, p, 5 + n);
}

void GlLeader::input(uint32_t frame, uint8_t buttons)
{
    hist_[frame & (GL_RING - 1)] = buttons;
    newest_ = frame;
    uint32_t first = frame + 1 > GL_INPUT_HISTORY ? frame + 1 - GL_INPUT_HISTORY : 0;
    if (first < first_) first = first_;
    send_inputs(first, (int)(frame - first + 1));
}

bool GlLeader::wait_turn(uint32_t frame, int max_lead, int timeout_ms)
{
    uint32_t t0 = io_.ms(), seen = done_seq_;
    for (;;) {
        uint32_t d = done_;
        if ((int32_t)(frame - d) <= max_lead) return true;
        uint32_t now = io_.ms();
        // The CYD is missing buttons: send them again from the first one it lacks.
        uint32_t need = need_;
        if (need <= newest_ && now - last_resend_ > 30) {
            last_resend_ = now;
            if (need < first_ || newest_ - need >= GL_RING) { desync_ = true; return false; }
            send_inputs(need, (int)(newest_ - need + 1));
            resends++;
        }
        if (done_seq_ != seen) { seen = done_seq_; t0 = now; }
        if (now - t0 > (uint32_t)timeout_ms) return false;
        io_.idle(1);
    }
}

void GlLeader::own_hash(uint32_t frame, uint32_t h)
{
    int i = (frame / GL_HASH_EVERY) & 7;
    hash_v_[i] = h;
    hash_f_[i] = frame;
    if (fh_f_[i].load(std::memory_order_acquire) == frame && fh_v_[i] != h) desync_ = true;
}
