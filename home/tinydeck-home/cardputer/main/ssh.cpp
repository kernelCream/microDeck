// SSH: saved connections, password (or keyboard-interactive) login, an xterm shell. The CYD is the
// terminal (64 x 27); the Cardputer shows a window of it that follows the cursor. Host keys are
// remembered the first time (SHA-256 fingerprint) and a change is refused with a warning.
#include <memory>
#include <new>
#include "menu.h"
#include "net.h"
#include "vt.h"
#include "vtdraw.h"
#include "nvs.h"
#include "esp_log.h"
#include "lwip/sockets.h"
#include "lwip/netdb.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include <libssh2.h>
#include <string.h>

namespace {
const char *TAG = "ssh";
uint16_t ACC() { return APPS[A_SSH].accent; }
constexpr int COLS = 64, ROWS = 27;

// ---------------------------------------------------------------- saved connections
struct Profile { char name[24], host[64], user[32], pass[64]; uint16_t port; };
int load_profiles(Profile *p, int max)
{
    nvs_handle_t h;
    if (nvs_open("ssh", NVS_READONLY, &h) != ESP_OK) return 0;
    size_t n = sizeof(Profile) * max;
    int k = nvs_get_blob(h, "prof", p, &n) == ESP_OK ? (int)(n / sizeof(Profile)) : 0;
    nvs_close(h);
    return k;
}
void save_profiles(const Profile *p, int k)
{
    nvs_handle_t h;
    if (nvs_open("ssh", NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_blob(h, "prof", p, sizeof(Profile) * k);
    nvs_commit(h);
    nvs_close(h);
}
// known hosts: "host:port" -> SHA-256 of its key
bool known_fp(const char *hp, uint8_t *fp)
{
    nvs_handle_t h;
    if (nvs_open("sshkh", NVS_READONLY, &h) != ESP_OK) return false;
    char key[16];
    uint32_t hsh = 2166136261u;
    for (const char *c = hp; *c; c++) hsh = (hsh ^ (uint8_t)*c) * 16777619u;
    snprintf(key, sizeof key, "k%08lx", (unsigned long)hsh);
    size_t n = 32;
    bool ok = nvs_get_blob(h, key, fp, &n) == ESP_OK && n == 32;
    nvs_close(h);
    return ok;
}
void store_fp(const char *hp, const uint8_t *fp)
{
    nvs_handle_t h;
    if (nvs_open("sshkh", NVS_READWRITE, &h) != ESP_OK) return;
    char key[16];
    uint32_t hsh = 2166136261u;
    for (const char *c = hp; *c; c++) hsh = (hsh ^ (uint8_t)*c) * 16777619u;
    snprintf(key, sizeof key, "k%08lx", (unsigned long)hsh);
    nvs_set_blob(h, key, fp, 32);
    nvs_commit(h);
    nvs_close(h);
}

// ---------------------------------------------------------------- the session (its own task)
struct Session {
    Profile prof;
    volatile int state = 0;            // 0 connecting, 1 running, 2 ended
    char status[64] = "connecting...";
    StreamBufferHandle_t in = nullptr, out = nullptr;   // keys to the server, its output to us
    volatile bool stop = false, accept_new_key = false;
    char fp_text[100] = "";
    volatile bool key_changed = false;
};

void kbd_cb(const char *, int, const char *, int, int num_prompts, const LIBSSH2_USERAUTH_KBDINT_PROMPT *, LIBSSH2_USERAUTH_KBDINT_RESPONSE *responses, void **abstract)
{
    Session *s = (Session *)*abstract;
    for (int i = 0; i < num_prompts; i++) {
        responses[i].text = strdup(s->prof.pass);
        responses[i].length = (unsigned)strlen(s->prof.pass);
    }
}

void session_task(void *arg)
{
    Session *s = (Session *)arg;
    int sock = -1;
    LIBSSH2_SESSION *ss = nullptr;
    LIBSSH2_CHANNEL *ch = nullptr;
    auto fail = [&](const char *why) { snprintf(s->status, sizeof s->status, "%s", why); ESP_LOGW(TAG, "%s", why); };
    do {
        // resolve and connect
        snprintf(s->status, sizeof s->status, "looking up %s...", s->prof.host);
        struct addrinfo hints = {}, *res = nullptr;
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_STREAM;
        char port[8];
        snprintf(port, sizeof port, "%u", s->prof.port ? s->prof.port : 22);
        if (getaddrinfo(s->prof.host, port, &hints, &res) != 0 || !res) { fail("host not found"); break; }
        sock = socket(AF_INET, SOCK_STREAM, 0);
        snprintf(s->status, sizeof s->status, "connecting to %s...", s->prof.host);
        struct timeval tv = {8, 0};
        setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
        setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
        int r = connect(sock, res->ai_addr, res->ai_addrlen);
        freeaddrinfo(res);
        if (r != 0) { fail("could not connect"); break; }
        int one = 1;
        setsockopt(sock, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
        // the SSH handshake
        snprintf(s->status, sizeof s->status, "handshake...");
        ss = libssh2_session_init_ex(nullptr, nullptr, nullptr, s);
        if (!ss) { fail("out of memory"); break; }
        libssh2_session_set_blocking(ss, 1);
        libssh2_session_set_timeout(ss, 15000);
        if (libssh2_session_handshake(ss, sock)) { char *m; libssh2_session_last_error(ss, &m, nullptr, 0); fail(m && *m ? m : "handshake failed"); break; }
        // is this the server we met before?
        const char *fp = libssh2_hostkey_hash(ss, LIBSSH2_HOSTKEY_HASH_SHA256);
        char hp[80];
        snprintf(hp, sizeof hp, "%s:%s", s->prof.host, port);
        uint8_t known[32];
        if (fp) {
            int k = 0;
            for (int i = 0; i < 12; i++) k += snprintf(s->fp_text + k, sizeof s->fp_text - k, "%02x%s", (uint8_t)fp[i], i < 11 ? ":" : "...");
            if (known_fp(hp, known)) {
                if (memcmp(known, fp, 32)) {
                    s->key_changed = true;
                    fail("HOST KEY CHANGED - refused");
                    break;
                }
            } else store_fp(hp, (const uint8_t *)fp);   // first meeting: remember it
        }
        // log in
        snprintf(s->status, sizeof s->status, "logging in as %s...", s->prof.user);
        char *methods = libssh2_userauth_list(ss, s->prof.user, (unsigned)strlen(s->prof.user));
        int auth = -1;
        if (methods && strstr(methods, "password")) auth = libssh2_userauth_password(ss, s->prof.user, s->prof.pass);
        if (auth && methods && strstr(methods, "keyboard-interactive")) auth = libssh2_userauth_keyboard_interactive(ss, s->prof.user, kbd_cb);
        if (auth) { fail(methods ? "login refused (wrong password?)" : "login refused"); break; }
        // a shell in an xterm
        ch = libssh2_channel_open_session(ss);
        if (!ch) { fail("no session channel"); break; }
        libssh2_channel_setenv(ch, "LANG", "C.UTF-8");
        if (libssh2_channel_request_pty_ex(ch, "xterm-256color", 14, nullptr, 0, COLS, ROWS, 0, 0)) { fail("no terminal"); break; }
        if (libssh2_channel_shell(ch)) { fail("no shell"); break; }
        libssh2_session_set_blocking(ss, 0);
        s->state = 1;
        snprintf(s->status, sizeof s->status, "%s@%s", s->prof.user, s->prof.host);
        static char buf[512];
        while (!s->stop) {
            bool idle = true;
            ssize_t n = libssh2_channel_read(ch, buf, sizeof buf);
            if (n > 0) { xStreamBufferSend(s->out, buf, n, pdMS_TO_TICKS(200)); idle = false; }
            else if (n != LIBSSH2_ERROR_EAGAIN && n < 0) { fail("connection lost"); break; }
            n = libssh2_channel_read_stderr(ch, buf, sizeof buf);
            if (n > 0) { xStreamBufferSend(s->out, buf, n, pdMS_TO_TICKS(200)); idle = false; }
            if (libssh2_channel_eof(ch)) { fail("session ended"); break; }
            size_t k = xStreamBufferReceive(s->in, buf, sizeof buf, 0);
            if (k > 0) {
                size_t off = 0;
                while (off < k) {
                    ssize_t w = libssh2_channel_write(ch, buf + off, k - off);
                    if (w == LIBSSH2_ERROR_EAGAIN) { vTaskDelay(1); continue; }
                    if (w < 0) break;
                    off += w;
                }
                idle = false;
            }
            if (idle) vTaskDelay(pdMS_TO_TICKS(10));
        }
    } while (0);
    if (ch) { libssh2_channel_close(ch); libssh2_channel_free(ch); }
    if (ss) { libssh2_session_disconnect(ss, "bye"); libssh2_session_free(ss); }
    if (sock >= 0) close(sock);
    s->state = 2;
    vTaskDelete(nullptr);
}

// ---------------------------------------------------------------- the terminal page
class Terminal : public Page {
    std::unique_ptr<uint16_t[]> row_;   // a row of the terminal, drawn

public:
    explicit Terminal(const Profile &p)
    {
        s_ = new Session();
        s_->prof = p;
        s_->in = xStreamBufferCreate(1024, 1);
        s_->out = xStreamBufferCreate(8192, 1);
        term_.init(ROWS, COLS);
        pal_.init(0xd8d8d8, 0x000000, 0x9a7cff);
        pal_.swap_bytes = true;
        xTaskCreatePinnedToCore(session_task, "ssh", 12288, s_, 8, nullptr, 0);
    }
    ~Terminal() override
    {
        s_->stop = true;
        for (int i = 0; i < 100 && s_->state != 2; i++) vTaskDelay(pdMS_TO_TICKS(20));
        if (s_->state == 2) { vStreamBufferDelete(s_->in); vStreamBufferDelete(s_->out); delete s_; }   // else the task still owns it: leak it rather than crash
    }
    uint8_t page_id() override { return P_SSH; }
    int icon() override { return I_SSH; }
    uint16_t accent() override { return ACC(); }
    void key(const kbd::Event &e) override
    {
        if (s_->state == 2) { if (e.nav == kbd::N_BACK || e.key == kbd::K_ENTER) nav::pop(); return; }
        if (e.fn && e.key == kbd::K_ENTER) { nav::pop(); return; }   // Fn+Enter hangs up
        char b[8];
        int n = 0;
        if (e.fn) {
            switch (e.key) {
                case kbd::K_SEMI: n = snprintf(b, sizeof b, "\x1b[A"); break;
                case kbd::K_DOT: n = snprintf(b, sizeof b, "\x1b[B"); break;
                case kbd::K_SLASH: n = snprintf(b, sizeof b, "\x1b[C"); break;
                case kbd::K_COMMA: n = snprintf(b, sizeof b, "\x1b[D"); break;
                case kbd::K_GRAVE: b[0] = 0x1b; n = 1; break;
                case kbd::K_BS: n = snprintf(b, sizeof b, "\x1b[3~"); break;
                default: break;
            }
        } else if (e.ctrl && e.ch) { b[0] = (char)(e.ch & 0x1f); n = 1; }
        else if (e.key == kbd::K_ENTER) { b[0] = '\r'; n = 1; }
        else if (e.key == kbd::K_BS) { b[0] = 0x7f; n = 1; }
        else if (e.key == kbd::K_TAB) { b[0] = '\t'; n = 1; }
        else if (e.ch) { b[0] = e.ch; n = 1; }
        if (n) xStreamBufferSend(s_->in, b, n, 0);
    }
    void touch(uint8_t a, uint8_t) override { if (a == TA_BACK && s_->state == 2) nav::pop(); }
    void tick(float dt) override
    {
        t_ += dt;
        static char buf[480];
        size_t n;
        while ((n = xStreamBufferReceive(s_->out, buf, sizeof buf, 0)) > 0) {
            term_.feed(buf, n);
            lnk::send(L_TERM, buf, (int)n);   // the CYD runs the same terminal
        }
    }
    bool animating() override { return true; }
    void draw(Gfx &g) override
    {
        g.fill(0, 0, 240, 135, 0);
        g.fill(0, 0, 240, 12, th::CARD);
        g.text(4, 6, s_->status, th::f_small(), s_->state == 2 ? th::BAD : ACC(), lgfx::middle_left);
        if (s_->state != 1) {
            if (s_->key_changed) {
                g.text(120, 50, "The server's key has changed!", th::f_body(), th::BAD, lgfx::middle_center);
                g.text(120, 68, "It may not be the same computer.", th::f_small(), th::TEXT, lgfx::middle_center);
                g.text(120, 82, "Refused, to be safe.", th::f_small(), th::TEXT, lgfx::middle_center);
            } else if (s_->state == 0) {
                g.text(120, 64, "connecting...", th::f_body(), th::DIM, lgfx::middle_center);
            }
            if (s_->fp_text[0]) g.text(120, 112, s_->fp_text, th::f_small(), th::FAINT, lgfx::middle_center);
            if (s_->state == 2) g.text(120, 126, "Enter: back", th::f_small(), th::DIM, lgfx::middle_center);
            return;
        }
        // a 40 x 12 window (6x10 font) that follows the cursor
        const TermFont &f = f6x10;
        int vc = 240 / f.w, vr = (135 - 13) / f.h;
        int c0 = term_.x - vc + 8;
        c0 = c0 < 0 ? 0 : c0 > COLS - vc ? COLS - vc : c0;
        int r0 = term_.y - vr + 1;
        r0 = r0 < 0 ? 0 : r0 > ROWS - vr ? ROWS - vr : r0;
        if (!row_) row_.reset(new (std::nothrow) uint16_t[240 * 10]);   // (the page's own: no RAM held when SSH is closed)
        uint16_t *row = row_.get();
        if (!row) return;
        for (int r = 0; r < vr; r++) {
            int y = 13 + r * f.h;
            if (!g.rows(y, f.h)) continue;
            bool cur = r0 + r == term_.y && fmodf(t_, 1) < 0.6f;
            vt::draw_row(term_, r0 + r, f, pal_, row, vc * f.w, c0, vc, cur ? term_.x - c0 : -1, true);
            g.image(0, y, vc * f.w, f.h, row);
        }
    }
    void sync(bool all) override
    {
        if (all) {
            char t[26];
            snprintf(t, sizeof t, "%.25s", s_->status);
            lnk::page(P_SSH, 0, 0, 0, t);
            // a CYD that (re)started: repaint its terminal from ours
            std::unique_ptr<char[]> buf(new (std::nothrow) char[8192]);   // (only while it's sent)
            size_t n = buf ? term_.dump(buf.get(), 8192) : 0;
            for (size_t o = 0; o < n; o += 400) lnk::send(L_TERM, buf.get() + o, (int)(n - o < 400 ? n - o : 400));
        } else if (s_->state != last_state_) {
            last_state_ = s_->state;
            char t[26];
            snprintf(t, sizeof t, "%.25s", s_->status);
            lnk::page(P_SSH, 0, 0, 0, t);
        }
    }

private:
    Session *s_;
    vt::Term term_;
    vt::Palette pal_;
    float t_ = 0;
    int last_state_ = -1;
};

// ---------------------------------------------------------------- the connections
class SshMenu : public MenuPage {
public:
    bool heavy() override { return true; }
    SshMenu() : MenuPage("SSH", I_SSH, ACC()) { rebuild(); }
    void enter() override { MenuPage::enter(); rebuild(); }
    void rebuild()
    {
        items.clear();
        Profile p[8];
        int k = load_profiles(p, 8);
        items.push_back({"New connection...", nullptr, nullptr, [this] { add(); }, 0});
        if (k) items.push_back({"SAVED  (Enter connects, Del deletes)", nullptr, nullptr, nullptr, MI_HEADER});
        for (int i = 0; i < k; i++) {
            Profile pr = p[i];
            std::string v = std::string(pr.user) + "@" + pr.host;
            items.push_back({pr.name, [v] { return v.size() > 22 ? v.substr(0, 21) + "~" : v; }, nullptr, [pr] {
                                 if (!net::connected()) { toast(2, "Connect to Wi-Fi first"); return; }
                                 nav::push(new Terminal(pr));
                             }, 0});
        }
        on_key = [this](const kbd::Event &e) {
            if (e.key == kbd::K_BS && sel_ >= 2) {   // delete the selected connection
                Profile p[8];
                int k = load_profiles(p, 8), idx = sel_ - 2;
                if (idx >= 0 && idx < k) {
                    for (int j = idx; j < k - 1; j++) p[j] = p[j + 1];
                    save_profiles(p, k - 1);
                    toast(0, "Deleted");
                    sel_ = 0;
                    rebuild();
                }
                return true;
            }
            return false;
        };
        if (sel_ >= (int)items.size()) sel_ = 0;
    }
    void add()
    {
        auto *np = new Profile();
        memset(np, 0, sizeof *np);
        np->port = 22;
        nav::push(new TextInputPage("New connection", "Host name or IP (host:port works)", "", false, [np](const std::string &h) {
            std::string host = h;
            size_t c = host.rfind(':');
            if (c != std::string::npos) { np->port = (uint16_t)atoi(host.c_str() + c + 1); host = host.substr(0, c); }
            snprintf(np->host, sizeof np->host, "%s", host.c_str());
            nav::push(new TextInputPage(np->host, "User name", "", false, [np](const std::string &u) {
                snprintf(np->user, sizeof np->user, "%s", u.c_str());
                nav::push(new TextInputPage(np->host, "Password (kept on this device)", "", true, [np](const std::string &pw) {
                    snprintf(np->pass, sizeof np->pass, "%s", pw.c_str());
                    snprintf(np->name, sizeof np->name, "%.23s", np->host);
                    Profile p[8];
                    int k = load_profiles(p, 8);
                    if (k == 8) k = 7;
                    for (int j = k; j > 0; j--) p[j] = p[j - 1];
                    p[0] = *np;
                    save_profiles(p, k + 1);
                    Profile go = *np;
                    delete np;
                    if (net::connected()) nav::push(new Terminal(go));
                    else toast(2, "Saved. Connect to Wi-Fi first");
                }));
            }));
        }));
    }
};
}  // namespace

Page *make_ssh() { return new SshMenu(); }
