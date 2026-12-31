// Connecting: the name, the wire, the handshake, who the other side is, and signing in.
#include "ssh.h"
#include "../kernel/net.h"
#include "mbedtls/sha256.h"
#include <algorithm>
#include <errno.h>
#include <fcntl.h>
#include <mutex>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

using os::eprintf;

namespace ssh {

bool stop() { return os::check(); }

std::string ask(const std::string &prompt, bool echo, bool *ok)
{
    os::FileP t = os::tty();
    if (ok) *ok = false;
    if (!t) return "";
    const os::Termios was = os::tty_getattr();
    os::Termios q;
    q.echo = echo;
    os::flush();
    os::tty_setattr(q);
    t->write(prompt.data(), prompt.size());
    std::string s;
    char c;
    bool got = false;
    while (!stop()) {
        const long k = t->read(&c, 1);
        if (k <= 0) break;
        if (c == '\n') { got = true; break; }
        s += c;
    }
    os::tty_setattr(was);
    if (!echo || !got) t->write("\n", 1);
    if (ok) *ok = got;
    return got ? s : "";
}

bool Conn::pause(int ms)
{
    const uint64_t until = os::micros() + (uint64_t)ms * 1000;
    while (!stop()) {
        fd_set r, w;
        FD_ZERO(&r); FD_ZERO(&w);
        const int d = s ? libssh2_session_block_directions(s) : LIBSSH2_SESSION_BLOCK_INBOUND;
        if (d & LIBSSH2_SESSION_BLOCK_OUTBOUND) FD_SET(fd, &w);
        if (d & LIBSSH2_SESSION_BLOCK_INBOUND || !d) FD_SET(fd, &r);
        struct timeval tv = {0, 50000};
        if (select(fd + 1, &r, &w, nullptr, &tv) > 0) return true;
        if (os::micros() > until) return false;
    }
    return false;
}
int Conn::run(const std::function<int()> &fn, int ms)
{
    const uint64_t until = os::micros() + (uint64_t)ms * 1000;
    int r;
    while ((r = fn()) == LIBSSH2_ERROR_EAGAIN) {
        pause(500);
        if (stop()) return LIBSSH2_ERROR_SOCKET_DISCONNECT;
        if (ms && os::micros() > until) return LIBSSH2_ERROR_TIMEOUT;
    }
    return r;
}
LIBSSH2_CHANNEL *Conn::channel(const std::function<LIBSSH2_CHANNEL *()> &fn, int ms)
{
    LIBSSH2_CHANNEL *c = nullptr;
    run([&] { c = fn(); return c ? 0 : libssh2_session_last_errno(s) == LIBSSH2_ERROR_EAGAIN ? LIBSSH2_ERROR_EAGAIN : -1; }, ms);
    return c;
}
std::string Conn::why()
{
    char *m = nullptr;
    int n = 0;
    const int e = libssh2_session_last_error(s, &m, &n, 0);
    if (e == LIBSSH2_ERROR_SOCKET_DISCONNECT || e == LIBSSH2_ERROR_SOCKET_RECV || e == LIBSSH2_ERROR_SOCKET_SEND) return "Connection closed by " + ip + " port " + std::to_string(o.port);
    return e && m ? std::string(m, n) : "the other side didn't answer";
}

bool Conn::dial()
{
    uint32_t a;
    if (!net::aton(o.host, &a)) {
        struct addrinfo h = {}, *r = nullptr;
        h.ai_family = AF_INET;
        if (getaddrinfo(o.host.c_str(), nullptr, &h, &r) || !r) {
            eprintf("ssh: Could not resolve hostname %s: Name or service not known\n", o.host.c_str());
            if (o.host.find('.') == std::string::npos && !o.quiet) eprintf("(On your own network, try %s.local or its address.)\n", o.host.c_str());
            return false;
        }
        a = ((struct sockaddr_in *)r->ai_addr)->sin_addr.s_addr;
        freeaddrinfo(r);
    }
    ip = net::ntoa(a);
    if (o.verbose) eprintf("debug1: Connecting to %s [%s] port %d.\n", o.host.c_str(), ip.c_str(), o.port);
    auto fail = [&](int e) { eprintf("ssh: connect to host %s port %d: %s\n", o.host.c_str(), o.port, os::errstr(e)); if (fd >= 0) ::close(fd); fd = -1; return false; };
    fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) return fail(errno);
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    int one = 1;
    setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);   // each key goes at once
    struct sockaddr_in sa = {};
    sa.sin_family = AF_INET, sa.sin_port = htons((uint16_t)o.port), sa.sin_addr.s_addr = a;
    if (connect(fd, (struct sockaddr *)&sa, sizeof sa) < 0) {
        if (errno != EINPROGRESS) return fail(errno);
        const uint64_t until = os::micros() + (uint64_t)o.timeout * 1000000;
        for (;;) {
            fd_set w;
            FD_ZERO(&w); FD_SET(fd, &w);
            struct timeval tv = {0, 50000};
            if (select(fd + 1, nullptr, &w, nullptr, &tv) > 0) break;
            if (stop()) { ::close(fd); fd = -1; return false; }
            if (os::micros() > until) return fail(ETIMEDOUT);
        }
        int e = 0;
        socklen_t n = sizeof e;
        getsockopt(fd, SOL_SOCKET, SO_ERROR, &e, &n);
        if (e) return fail(e == ECONNRESET ? ECONNREFUSED : e);   // lwIP's word for it
    }
    return true;
}

bool Conn::hello()
{
    static std::once_flag once;
    std::call_once(once, [] { libssh2_init(0); });
    s = libssh2_session_init_ex(nullptr, nullptr, nullptr, this);
    if (!s) { eprintf("ssh: out of memory\n"); return false; }
    libssh2_session_set_blocking(s, 0);
    libssh2_session_banner_set(s, "SSH-2.0-Tandem_1.0");
    // the kinds of key known of this machine first, so that it shows the one that can be compared
    std::string hk;
    std::vector<std::string> kinds = known_types(o.known, host_name(o.host, o.port));
    for (const char *k : {"ssh-ed25519", "ecdsa-sha2-nistp256", "ecdsa-sha2-nistp384", "ecdsa-sha2-nistp521", "ssh-rsa"})
        if (std::find(kinds.begin(), kinds.end(), k) == kinds.end()) kinds.push_back(k);
    for (auto &k : kinds) hk += (hk.empty() ? "" : ",") + (k == "ssh-rsa" ? std::string("rsa-sha2-512,rsa-sha2-256") : k);
    libssh2_session_method_pref(s, LIBSSH2_METHOD_HOSTKEY, hk.c_str());
    libssh2_session_method_pref(s, LIBSSH2_METHOD_KEX, "curve25519-sha256,curve25519-sha256@libssh.org,ecdh-sha2-nistp256,ecdh-sha2-nistp384,ecdh-sha2-nistp521,"
                                                       "diffie-hellman-group16-sha512,diffie-hellman-group14-sha256");
    for (int m : {LIBSSH2_METHOD_CRYPT_CS, LIBSSH2_METHOD_CRYPT_SC})
        if (!o.ciphers.empty()) { if (libssh2_session_method_pref(s, m, o.ciphers.c_str())) { eprintf("Unknown cipher type '%s'\n", o.ciphers.c_str()); return false; } }
        else libssh2_session_method_pref(s, m, "aes128-gcm@openssh.com,aes256-gcm@openssh.com,aes128-ctr,aes256-ctr,aes192-ctr,chacha20-poly1305@openssh.com");
    for (int m : {LIBSSH2_METHOD_MAC_CS, LIBSSH2_METHOD_MAC_SC})
        libssh2_session_method_pref(s, m, "hmac-sha2-256-etm@openssh.com,hmac-sha2-512-etm@openssh.com,hmac-sha2-256,hmac-sha2-512");
    const int r = run([&] { return libssh2_session_handshake(s, fd); }, o.timeout * 1000 + 20000);
    const char *b = libssh2_session_banner_get(s);
    banner = b ? b : "";
    if (r) {
        if (!stop()) eprintf("ssh: %s: %s\n", o.host.c_str(), r == LIBSSH2_ERROR_TIMEOUT ? "the other side doesn't go on" : why().c_str());
        return false;
    }
    if (o.verbose) {
        eprintf("debug1: Remote software: %s\n", banner.c_str());
        auto m = [&](int k) { const char *t = libssh2_session_methods(s, k); return t ? t : "?"; };
        eprintf("debug1: kex: algorithm: %s\ndebug1: kex: host key algorithm: %s\ndebug1: kex: cipher: %s MAC: %s\n", m(LIBSSH2_METHOD_KEX), m(LIBSSH2_METHOD_HOSTKEY), m(LIBSSH2_METHOD_CRYPT_SC), m(LIBSSH2_METHOD_MAC_SC));
    }
    return true;
}

bool Conn::check_host()
{
    size_t n = 0;
    int kind;
    const char *k = libssh2_session_hostkey(s, &n, &kind);
    if (!k || !n) { eprintf("ssh: %s showed no key\n", o.host.c_str()); return false; }
    const std::string blob(k, n), name = host_name(o.host, o.port), type = nice_type(type_of(blob)), print = fingerprint(blob);
    if (o.verbose) eprintf("debug1: Server host key: %s %s\n", type_of(blob).c_str(), print.c_str());
    int line = 0;
    const Known w = known_check(o.known, name, blob, &line);
    if (w == Known::YES) return true;
    if (w == Known::REVOKED) { eprintf("The key of %s is marked as revoked in %s:%d. Not connecting.\n", name.c_str(), o.known.c_str(), line); return false; }
    if (w == Known::CHANGED) {
        eprintf("@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@\n"
                "@ WARNING: REMOTE HOST IDENTIFICATION HAS CHANGED! @\n"
                "@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@\n"
                "Someone could be listening in, or %s was set up again.\n"
                "Its %s key is now\n%s.\n"
                "The one known is in %s:%d\n"
                "If you're sure it's right: ssh-keygen -R '%s'\n", o.host.c_str(), type.c_str(), print.c_str(), o.known.c_str(), line, name.c_str());
        if (o.strict != "no") { eprintf("Host key verification failed.\n"); return false; }
        o.auths = "publickey";   // as OpenSSH: go on if asked to, but no password for whoever that is
        eprintf("Password sign-in is off, to keep yours from whoever that is.\n");
        return true;
    }
    if (o.strict == "yes") { eprintf("No %s host key is known for %s and you have requested strict checking.\nHost key verification failed.\n", type.c_str(), name.c_str()); return false; }
    if (o.strict == "ask") {
        if (o.batch) { eprintf("Host key verification failed.\n"); return false; }
        std::string q = "The authenticity of host '" + name + " (" + ip + ")' can't be established.\n" + type + " key fingerprint is " + print +
                        ".\nAre you sure you want to continue connecting (yes/no/[fingerprint])? ";
        for (;;) {
            bool ok;
            std::string a = ask(q, true, &ok);
            const std::string l = util::lower(util::trim(a));
            if (l == "yes" || util::trim(a) == print) break;
            if (!ok || l == "no") { eprintf("Host key verification failed.\n"); return false; }
            q = "Please type 'yes', 'no' or the fingerprint: ";
        }
    }
    const int e = known_add(o.known, name, blob);
    if (e < 0) eprintf("Failed to add the host to the list of known hosts (%s): %s\n", o.known.c_str(), os::errstr(e));
    else if (!o.quiet) eprintf("Warning: Permanently added '%s' (%s) to the list of known hosts.\n", name.c_str(), type.c_str());
    return true;
}

// ---------------------------------------------------------------- signing in
bool Conn::try_key(const Key &k)
{
    std::string text = k.pub.empty() ? "" : type_of(k.pub) + " " + b64(k.pub), pass;
    for (int turn = 0; turn < (k.encrypted ? 4 : 1); turn++) {
        if (o.verbose) eprintf("debug1: Offering public key: %s %s\n", k.file.c_str(), k.pub.empty() ? "" : fingerprint(k.pub).c_str());
        const int r = run([&] {
            return libssh2_userauth_publickey_frommemory(s, o.user.data(), o.user.size(), text.empty() ? nullptr : text.data(), text.size(), k.text.data(), k.text.size(), pass.empty() ? nullptr : pass.c_str());
        }, 60000);
        if (!r) return true;
        char *m = nullptr;
        libssh2_session_last_error(s, &m, nullptr, 0);
        const bool mine = r != LIBSSH2_ERROR_AUTHENTICATION_FAILED && m && (strstr(m, "Callback") || strstr(m, "extract") || strstr(m, "private key") || strstr(m, "Unable to"));   // it would take this key, but it can't be read
        if (!mine || stop()) return false;
        if (!k.encrypted) { eprintf("Load key \"%s\": it can't be read\n", k.file.c_str()); return false; }
        if (o.batch || turn == 3) return false;
        bool ok;
        pass = ask("Enter passphrase for key '" + k.file + "': ", false, &ok);
        if (!ok || pass.empty()) return false;
    }
    return false;
}

static void kbdint(const char *name, int name_len, const char *text, int text_len, int n, const LIBSSH2_USERAUTH_KBDINT_PROMPT *p, LIBSSH2_USERAUTH_KBDINT_RESPONSE *r, void **abstract)
{
    Conn *c = (Conn *)*abstract;
    auto clean = [](const char *t, size_t k) { std::string o; for (size_t i = 0; i < k; i++) if ((unsigned char)t[i] >= ' ' || t[i] == '\n' || t[i] == '\t') o += t[i]; return o; };   // it's the other side's text: nothing that moves the cursor
    if (n && name_len > 0) eprintf("%s\n", clean(name, name_len).c_str());
    if (n && text_len > 0) eprintf("%s\n", clean(text, text_len).c_str());
    for (int i = 0; i < n; i++) {
        c->asked = true;
        const std::string a = c->o.batch ? "" : ask("(" + c->o.user + "@" + c->o.host + ") " + clean((const char *)p[i].text, p[i].length), p[i].echo);
        r[i].text = (char *)malloc(a.size() + 1);   // libssh2 frees it
        if (r[i].text) memcpy(r[i].text, a.c_str(), a.size() + 1);
        r[i].length = r[i].text ? (unsigned)a.size() : 0;
    }
}

bool Conn::sign_in()
{
    char *l = nullptr;
    const int e = run([&] { l = libssh2_userauth_list(s, o.user.data(), (unsigned)o.user.size()); return l || libssh2_userauth_authenticated(s) ? 0 : libssh2_session_last_errno(s) == LIBSSH2_ERROR_EAGAIN ? LIBSSH2_ERROR_EAGAIN : -1; }, 60000);
    char *text = nullptr;
    if (!libssh2_userauth_banner(s, &text) && text && !o.quiet) {
        std::string t;
        for (const char *p = text; *p; p++) if ((unsigned char)*p >= ' ' || *p == '\n' || *p == '\t') t += *p;
        eprintf("%s%s", t.c_str(), t.empty() || t.back() == '\n' ? "" : "\n");
    }
    if (e) { if (!stop()) eprintf("ssh: %s\n", why().c_str()); return false; }
    if (libssh2_userauth_authenticated(s)) return true;
    const std::string can = l;
    if (o.verbose) eprintf("debug1: Authentications that can continue: %s\n", can.c_str());
    auto may = [&](const char *m) {
        auto in = [&](const std::string &list) { auto v = util::split(list, ','); return std::find(v.begin(), v.end(), m) != v.end(); };
        return in(can) && (o.auths.empty() || in(o.auths)) && !stop() && !libssh2_userauth_authenticated(s);
    };
    if (may("publickey"))
        for (auto &f : o.keys) {
            Key k;
            std::string err;
            if (!load_key(f, &k, &err)) { eprintf("Load key \"%s\": %s\n", f.c_str(), err.c_str()); continue; }
            if (try_key(k)) return true;
            if (stop()) return false;
            if (libssh2_session_last_errno(s) == LIBSSH2_ERROR_SOCKET_DISCONNECT) { eprintf("%s\n", why().c_str()); return false; }
        }
    int tries = 3;
    if (may("keyboard-interactive") && !o.batch)
        for (; tries > 0; tries--) {
            asked = false;
            const int r = run([&] { return libssh2_userauth_keyboard_interactive_ex(s, o.user.data(), (unsigned)o.user.size(), kbdint); });
            if (!r) return true;
            if (stop()) return false;
            if (r != LIBSSH2_ERROR_AUTHENTICATION_FAILED || !asked) break;   // it had nothing to ask
            if (tries > 1) eprintf("Permission denied, please try again.\n");
        }
    if (may("password") && !o.batch && tries > 0)
        for (int i = 0; i < 3; i++) {
            bool ok;
            const std::string pw = ask(o.user + "@" + o.host + "'s password: ", false, &ok);
            if (!ok) return false;
            const int r = run([&] { return libssh2_userauth_password_ex(s, o.user.data(), (unsigned)o.user.size(), pw.data(), (unsigned)pw.size(), nullptr); }, 60000);
            if (!r) return true;
            if (stop()) return false;
            if (r == LIBSSH2_ERROR_PASSWORD_EXPIRED) { eprintf("The password has expired: sign in from a computer and change it.\n"); return false; }
            if (r != LIBSSH2_ERROR_AUTHENTICATION_FAILED) { eprintf("%s\n", why().c_str()); return false; }
            if (i < 2) eprintf("Permission denied, please try again.\n");
        }
    eprintf("%s@%s: Permission denied (%s).\n", o.user.c_str(), o.host.c_str(), can.c_str());
    if (o.user == os::self()->getenv("USER") && !o.quiet) eprintf("(You asked to sign in as %s. For another name: ssh name@%s)\n", o.user.c_str(), o.alias.c_str());
    return false;
}

bool Conn::open()
{
    if (!dial()) return false;
    if (!hello() || !check_host() || !sign_in()) { close(); return false; }
    if (o.verbose) eprintf("Authenticated to %s ([%s]:%d).\n", o.host.c_str(), ip.c_str(), o.port);
    if (o.alive > 0) libssh2_keepalive_config(s, 1, (unsigned)o.alive);
    return true;
}
void Conn::close()
{
    if (s) {
        for (int i = 0; i < 20; i++) {   // a goodbye, if it can be said quickly
            if (libssh2_session_disconnect(s, "bye") != LIBSSH2_ERROR_EAGAIN) break;
            os::wait_change(10);
        }
        for (int i = 0; i < 50 && libssh2_session_free(s) == LIBSSH2_ERROR_EAGAIN; i++) os::wait_change(10);
        s = nullptr;
    }
    if (fd >= 0) { ::close(fd); fd = -1; }
}

int Conn::exec(const std::string &cmd, const std::string &in, std::string *out)
{
    LIBSSH2_CHANNEL *c = channel([&] { return libssh2_channel_open_session(s); });
    if (!c) return -1;
    int st = -1;
    if (!run([&] { return libssh2_channel_exec(c, cmd.c_str()); }, 30000)) {
        size_t at = 0;
        bool sent = false;
        char b[2048];
        while (!stop()) {
            if (at < in.size()) { const long k = libssh2_channel_write(c, in.data() + at, in.size() - at); if (k > 0) at += k; else if (k != LIBSSH2_ERROR_EAGAIN) break; }
            else if (!sent) sent = libssh2_channel_send_eof(c) != LIBSSH2_ERROR_EAGAIN;
            long k = libssh2_channel_read(c, b, sizeof b);
            if (k > 0) { if (out) out->append(b, k); continue; }
            if (k < 0 && k != LIBSSH2_ERROR_EAGAIN) break;
            k = libssh2_channel_read_stderr(c, b, sizeof b);
            if (k > 0) { if (out) out->append(b, k); continue; }
            if (libssh2_channel_eof(c)) break;
            pause(500);
        }
        run([&] { return libssh2_channel_close(c); }, 3000);
        run([&] { return libssh2_channel_wait_closed(c); }, 3000);
        st = libssh2_channel_get_exit_status(c);
    }
    run([&] { return libssh2_channel_free(c); }, 3000);
    return st;
}

}  // namespace ssh
