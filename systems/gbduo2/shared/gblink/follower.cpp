#include "follower.h"

GlFollower *GlFollower::s_self;

static inline uint32_t rd32(const uint8_t *p) { return p[0] | p[1] << 8 | p[2] << 16 | (uint32_t)p[3] << 24; }

void GlFollower::send(uint8_t type, const void *p, int n)
{
    uint8_t b[8 + 64];
    if (n > 64) return;
    h_.write(b, gl_frame(b, GL_SYNC1, type, p, n));
}

void GlFollower::ack(uint8_t kind, uint8_t st, uint32_t off)
{
    GlAck a = {kind, st, off};
    send(GL_ACK, &a, sizeof a);
    t_ack_ = h_.ms();
}

void GlFollower::busy_cb(int pct)
{
    if (s_self) s_self->ack(s_self->kind_, GL_ACK_BUSY, (uint32_t)pct);
}

void GlFollower::on_frame(uint8_t type, const uint8_t *p, int n)
{
    switch (type) {
        case GL_HELLO: {
            GlHelloR r = {};
            r.version = GL_VERSION;
            h_.hello(&r);
            r.session = session_;
            send(GL_HELLO_R, &r, sizeof r);
            break;
        }
        case GL_ROM_QUERY:
            if (n >= (int)sizeof(GlRomId)) {
                GlRomId id;
                memcpy(&id, p, sizeof id);
                uint8_t have = h_.rom_have(id.size, id.crc) ? 1 : 0;
                send(GL_ROM_R, &have, 1);
            }
            break;
        case GL_BLOB_BEGIN: {
            if (n < (int)sizeof(GlBlobBegin)) break;
            GlBlobBegin b;
            memcpy(&b, p, sizeof b);
            if (blob_on_ && b.kind == kind_ && b.total == total_ && b.crc == crc_ && b.frame == frame_ && !result_) {
                ack(kind_, GL_ACK_OK, rx_off_);   // a BEGIN sent again: we are already on it
                break;
            }
            kind_ = b.kind;
            total_ = b.total;
            crc_ = b.crc;
            frame_ = b.frame;
            aacc_ = b.aacc;
            rx_off_ = 0;
            rx_crc_ = 0;
            acked_ = 0;
            result_ = 0;
            blob_on_ = false;
            bool ok;
            if (kind_ == GL_KIND_ROM) {
                s_self = this;
                ok = h_.rom_begin(total_, crc_, busy_cb);
            } else if (kind_ == GL_KIND_STATE && session_) {
                state_ok_ = false;
                nreg_ = h_.state_begin(total_, reg_, 8);
                ok = nreg_ >= 0;
            } else ok = false;
            blob_on_ = ok;
            ack(kind_, ok ? GL_ACK_OK : GL_ACK_FAIL, 0);
            break;
        }
        case GL_BLOB_DATA: {
            if (n < 5 || !blob_on_ || p[0] != kind_ || result_) break;
            uint32_t off = rd32(p + 1), k = (uint32_t)(n - 5);
            const uint8_t *d = p + 5;
            if (off != rx_off_ || off + k > total_) {
                // out of order: say where we are (not too often: the rest of the window is coming too)
                if (h_.ms() - t_ack_ > 20) ack(kind_, GL_ACK_OK, rx_off_);
                blob_errors++;
                break;
            }
            bool ok = true;
            if (kind_ == GL_KIND_ROM) ok = h_.rom_write(off, d, k);
            else {
                uint32_t o = off, left = k;
                const uint8_t *s = d;
                for (int i = 0; i < nreg_ && left; i++) {
                    if (o >= reg_[i].n) { o -= reg_[i].n; continue; }
                    uint32_t c = reg_[i].n - o < left ? reg_[i].n - o : left;
                    memcpy((uint8_t *)reg_[i].p + o, s, c);
                    s += c;
                    left -= c;
                    o = 0;
                }
            }
            if (!ok) {
                blob_on_ = false;
                ack(kind_, GL_ACK_FAIL, rx_off_);
                break;
            }
            rx_crc_ = gl_crc32(rx_crc_, d, k);
            rx_off_ += k;
            blob_bytes += k;
            if (rx_off_ - acked_ >= 2048 || rx_off_ == total_) {
                acked_ = rx_off_;
                ack(kind_, GL_ACK_OK, rx_off_);
            }
            break;
        }
        case GL_BLOB_END: {
            if (n < 1 || p[0] != kind_) break;
            if (result_) { ack(kind_, result_, total_); break; }   // asked again
            if (!blob_on_ || rx_off_ != total_) { ack(kind_, GL_ACK_OK, rx_off_); break; }
            bool ok = rx_crc_ == crc_;
            if (kind_ == GL_KIND_ROM) ok = ok && h_.rom_end(total_, crc_);
            else {
                if (ok) {
                    next_ = frame_ + 1;
                    for (auto &f : slot_f_) f.store(0, std::memory_order_relaxed);
                }
                h_.state_end(ok, frame_, aacc_);
                state_ok_ = ok;
            }
            result_ = ok ? GL_ACK_DONE : GL_ACK_FAIL;
            blob_on_ = false;
            ack(kind_, result_, total_);
            break;
        }
        case GL_OPEN: {
            if (n < (int)sizeof(GlOpen)) break;
            GlOpen o;
            memcpy(&o, p, sizeof o);
            uint8_t r[3];
            if (session_ == o.session && session_) r[0] = 0;   // asked again
            else {
                state_ok_ = false;
                session_ = 0;
                int e = h_.open(o);
                r[0] = (uint8_t)(e < 0 ? 255 : e);
                if (!e) session_ = o.session;
            }
            r[1] = (uint8_t)session_;
            r[2] = (uint8_t)(session_ >> 8);
            send(GL_OPEN_R, r, 3);
            break;
        }
        case GL_INPUT: {
            if (n < 5 || !state_ok_) break;
            uint32_t first = rd32(p);
            int cnt = p[4];
            if (n < 5 + cnt) break;
            uint32_t nx = next_;
            for (int i = 0; i < cnt; i++) {
                uint32_t f = first + i;
                if ((int32_t)(f - nx) < 0 || f - nx >= GL_RING) continue;
                int s = f & (GL_RING - 1);
                slot_b_[s] = p[5 + i];
                slot_f_[s].store(f, std::memory_order_release);
            }
            break;
        }
        case GL_CFG:
            if (n >= (int)sizeof(GlCfg)) {
                GlCfg c;
                memcpy(&c, p, sizeof c);
                paused_ = c.paused;
                h_.cfg(c);
            }
            break;
        case GL_CLOSE:
            if (session_) {
                session_ = 0;
                state_ok_ = false;
                h_.close();
            }
            break;
        default: break;
    }
}

bool GlFollower::take(uint32_t *frame, uint8_t *buttons)
{
    if (!state_ok_) return false;
    uint32_t nx = next_;
    int s = nx & (GL_RING - 1);
    if (slot_f_[s].load(std::memory_order_acquire) != nx) return false;
    *buttons = slot_b_[s];
    *frame = nx;
    next_ = nx + 1;
    return true;
}

int GlFollower::pending() const
{
    uint32_t nx = next_;
    int k = 0;
    while (k < GL_RING && slot_f_[(nx + k) & (GL_RING - 1)].load(std::memory_order_acquire) == nx + k) k++;
    return k;
}

void GlFollower::report(GlDone d)
{
    d.session = session_;
    d.next_need = next_ + (uint32_t)pending();
    if (!session_) d.flags |= GL_DONE_NOSESSION;
    if (paused_) d.flags |= GL_DONE_PAUSED;
    if (state_ok_) d.flags |= GL_DONE_STATE_OK;
    last_ = d;
    t_report_ = h_.ms();
    send(GL_DONE, &d, sizeof d);
}

void GlFollower::tick()
{
    if (!session_) return;
    if (h_.ms() - t_report_ < 100) return;
    report(last_);
}
