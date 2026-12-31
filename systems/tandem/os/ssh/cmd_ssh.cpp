// ssh: a shell on another computer, or one command there, and -L's ways through.
#include "ssh.h"
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <list>
#include <netinet/in.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

extern "C" int ssh2_transport_read(LIBSSH2_SESSION *session);
using os::eprintf;
using namespace ssh;

namespace {
struct Listener { int fd; const Forward *f; };
struct Tunnel {   // someone who came to a -L port, and the channel that takes them on
    int fd = -1;
    LIBSSH2_CHANNEL *c = nullptr;
    const Forward *f = nullptr;
    std::string to, from;              // on the way there, on the way back
    bool in_end = false, out_end = false, eof_sent = false;
};

struct Session {
    Conn &c;
    std::list<Tunnel> tunnels;
    std::vector<Listener> ports;
    explicit Session(Conn &k) : c(k) {}
    ~Session()
    {
        for (auto &t : tunnels) { if (t.fd >= 0) ::close(t.fd); if (t.c) c.run([&] { return libssh2_channel_free(t.c); }, 500); }
        for (auto &p : ports) ::close(p.fd);
    }
    bool listen_all()
    {
        for (auto &f : c.o.forwards) {
            const int fd = socket(AF_INET, SOCK_STREAM, 0);
            int one = 1;
            setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
            struct sockaddr_in sa = {};
            sa.sin_family = AF_INET, sa.sin_port = htons((uint16_t)f.port), sa.sin_addr.s_addr = inet_addr(f.bind.c_str());
            if (fd < 0 || bind(fd, (struct sockaddr *)&sa, sizeof sa) < 0 || listen(fd, 4) < 0) {
                eprintf("bind [%s]:%d: %s\nchannel_setup_fwd_listener_tcpip: cannot listen to port: %d\n", f.bind.c_str(), f.port, os::errstr(errno), f.port);
                if (fd >= 0) ::close(fd);
                return false;
            }
            fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
            ports.push_back({fd, &f});
        }
        return true;
    }
    // true: something moved
    bool pump()
    {
        bool any = false;
        for (auto &p : ports) {
            const int fd = accept(p.fd, nullptr, nullptr);
            if (fd < 0) continue;
            fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
            tunnels.emplace_back();
            tunnels.back().fd = fd, tunnels.back().f = p.f;
            any = true;
        }
        bool opening = false;   // libssh2 opens one channel at a time
        for (auto i = tunnels.begin(); i != tunnels.end();) {
            Tunnel &t = *i;
            char b[4096];
            bool dead = false;
            if (!t.c) {
                if (opening) { ++i; continue; }
                t.c = libssh2_channel_direct_tcpip_ex(c.s, t.f->host.c_str(), t.f->hport, "127.0.0.1", t.f->port);
                if (t.c) any = true;
                else if (libssh2_session_last_errno(c.s) == LIBSSH2_ERROR_EAGAIN) opening = true;
                else { eprintf("channel: open failed: %s:%d\r\n", t.f->host.c_str(), t.f->hport); dead = true; }
            } else {
                if (t.to.size() < 16384 && !t.in_end) {
                    const long k = recv(t.fd, b, sizeof b, 0);
                    if (k > 0) t.to.append(b, k), any = true;
                    else if (k == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) t.in_end = true;
                }
                if (!t.to.empty()) {
                    const long k = libssh2_channel_write(t.c, t.to.data(), t.to.size());
                    if (k > 0) t.to.erase(0, k), any = true;
                    else if (k < 0 && k != LIBSSH2_ERROR_EAGAIN) dead = true;
                } else if (t.in_end && !t.eof_sent) t.eof_sent = libssh2_channel_send_eof(t.c) != LIBSSH2_ERROR_EAGAIN;
                if (t.from.size() < 16384 && !t.out_end) {
                    const long k = libssh2_channel_read(t.c, b, sizeof b);
                    if (k > 0) t.from.append(b, k), any = true;
                    else if ((k < 0 && k != LIBSSH2_ERROR_EAGAIN) || libssh2_channel_eof(t.c)) t.out_end = true;
                }
                if (!t.from.empty()) {
                    const long k = send(t.fd, t.from.data(), t.from.size(), 0);
                    if (k > 0) t.from.erase(0, k), any = true;
                    else if (k < 0 && errno != EAGAIN && errno != EWOULDBLOCK) dead = true;
                } else if (t.out_end) dead = true;
            }
            if (dead) {
                ::close(t.fd);
                t.fd = -1;
                if (t.c) c.run([&] { return libssh2_channel_free(t.c); }, 2000);
                i = tunnels.erase(i);
                any = true;
            } else ++i;
        }
        return any;
    }
    bool alive(uint64_t heard)   // a line that's gone is noticed: nothing for alive_max askings
    {
        if (c.o.alive <= 0) return true;
        const uint64_t now = os::micros();
        if (now >= c.alive_at) {
            fd_set w;   // libssh2 can't take up again a question that was half sent: only when there's room
            FD_ZERO(&w); FD_SET(c.fd, &w);
            struct timeval tv = {0, 0};
            if (select(c.fd + 1, nullptr, &w, nullptr, &tv) <= 0) return now - heard < (uint64_t)c.o.alive * (c.o.alive_max + 1) * 1000000;
            int next = 0;
            if (libssh2_keepalive_send(c.s, &next)) return true;
            c.alive_at = now + (uint64_t)(next > 0 ? next : c.o.alive) * 1000000;
        }
        return now - heard < (uint64_t)c.o.alive * (c.o.alive_max + 1) * 1000000;
    }
};
}  // namespace

static const char USAGE[] =
    "usage: ssh [-46CNnqTtv] [-F configfile] [-i identity_file]\n"
    "           [-L [bind:]port:host:hostport] [-l login_name]\n"
    "           [-o option] [-p port] destination [command]\n"
    "  ssh name@192.168.1.20     a shell on another computer\n"
    "  ssh name@laptop.local ls  one command there\n"
    "On a line of its own ~. ends the connection.\n";

// Takes the options ssh, scp and sftp share. 1 taken, 0 not one of these, -1 wrong.
int ssh_option(char c, const char *v, Options *o, std::string *cfg, const char *cmd)
{
    std::string err;
    switch (c) {
        case 'i': {
            const std::string f = expand(v);
            if (!vfs::exists(f)) eprintf("Warning: Identity file %s not accessible: No such file or directory.\n", v);
            else o->keys.push_back(f);
            return 1;
        }
        case 'F': *cfg = expand(v); return 1;
        case 'o': if (!o->set(v, &err)) { eprintf("command-line line 0: %s\n", err.c_str()); return -1; } return 1;
        case 'c': o->ciphers = v; return 1;
        case 'v': o->verbose++; return 1;
        case 'q': o->quiet = true; return 1;
        case '4': case 'C': return 1;
        case '6': eprintf("%s: only IPv4 here\n", cmd); return -1;
        case 'J': eprintf("%s: going through another machine (-J) isn't supported here\n", cmd); return -1;
        default: return 0;
    }
}
bool ssh_settle(Options *o, const std::string &cfg)   // the config files after the command line: what came first stays
{
    std::string err;
    const bool ok = cfg.empty() ? o->read_config(home_file("config"), false, &err) && o->read_config("/etc/ssh/ssh_config", false, &err) : cfg == "none" || o->read_config(cfg, true, &err);
    if (!ok) { eprintf("%s\n", err.c_str()); return false; }
    o->finish();
    return true;
}

static int shell(Conn &c, Session &ss, bool pty)
{
    LIBSSH2_CHANNEL *ch = c.channel([&] { return libssh2_channel_open_ex(c.s, "session", 7, pty ? 64 * 1024 : 256 * 1024, 16384, nullptr, 0); });
    if (!ch) { if (!stop()) eprintf("ssh: %s\n", c.why().c_str()); return 255; }
    int rows = 24, cols = 80, st = 255;
    os::Termios was = os::tty_getattr();
    bool raw = false;
    if (pty) {
        os::tty_winsize(&rows, &cols);
        std::string term = os::self()->getenv("TERM");
        if (term.empty()) term = "xterm-256color";
        static const char modes[] = {3, 0, 0, 0, 127, 42, 0, 0, 0, 1, 0};   // Del rubs out, and letters may take several bytes (IUTF8)
        if (c.run([&] { return libssh2_channel_request_pty_ex(ch, term.data(), (unsigned)term.size(), modes, sizeof modes, cols, rows, 0, 0); }, 30000)) {
            if (!stop()) eprintf("PTY allocation request failed on channel 0\n");
            pty = false;
        }
    }
    const char *lang = nullptr;
    const std::string l = os::self()->getenv("LANG");
    if (!l.empty()) lang = l.c_str();
    if (lang) c.run([&] { return libssh2_channel_setenv_ex(ch, "LANG", 4, lang, (unsigned)strlen(lang)); }, 10000);   // refused as often as not, and no matter
    const int e = c.run([&] { return c.o.command.empty() ? libssh2_channel_shell(ch) : libssh2_channel_exec(ch, c.o.command.c_str()); }, 30000);
    if (e) { if (!stop()) eprintf("ssh: %s\n", c.why().c_str()); c.run([&] { return libssh2_channel_free(ch); }, 1000); return 255; }
    if (pty) {
        os::Termios t = was;
        t.icanon = t.echo = t.isig = t.icrnl = t.onlcr = t.ixon = false;
        os::tty_setattr(t);
        raw = true;
    }
    os::FileP in = os::get(0);
    const bool in_tty = os::isatty(0);
    bool in_end = !in, eof_sent = false, quit = false, lost = false, line_start = true, tilde = false;
    std::string to;
    static const size_t CHUNK = 4096;
    std::string b(CHUNK, 0);
    uint64_t heard = os::micros(), busy = heard;
    while (!quit) {
        if (stop()) break;
        bool any = false;
        // from there
        for (int k = 0; k < 8; k++) {
            const long n = libssh2_channel_read(ch, &b[0], CHUNK);
            if (n > 0) { any = true; heard = os::micros(); if (os::write(1, b.data(), n) < 0) { quit = true; break; } continue; }
            if (n < 0 && n != LIBSSH2_ERROR_EAGAIN) lost = true;
            break;
        }
        for (int k = 0; k < 4; k++) {
            const long n = libssh2_channel_read_stderr(ch, &b[0], CHUNK);
            if (n <= 0) break;
            any = true, heard = os::micros();
            os::write(2, b.data(), n);
        }
        if (lost || (libssh2_channel_eof(ch) && !any)) break;
        // from here
        while (!in_end && to.size() < CHUNK && in->readable_now()) {
            const long n = in->read(&b[0], in_tty && raw ? 256 : CHUNK);
            if (n == -EINTR) break;
            if (n <= 0) { in_end = true; break; }
            any = true;
            if (!(in_tty && raw)) { to.append(b, 0, n); continue; }
            for (long i = 0; i < n; i++) {
                const char k = b[i];
                if (tilde) {
                    tilde = false;
                    if (k == '.') { quit = true; break; }
                    if (k == '?') { os::write(1, "~?\r\n ~.  end the connection\r\n ~~  a ~\r\n", 40); line_start = true; continue; }
                    if (k != '~') to += '~';
                } else if (line_start && k == '~') { tilde = true; line_start = false; continue; }
                to += k;
                line_start = k == '\r' || k == '\n';
            }
            if (quit) break;
        }
        if (quit) break;
        if (!to.empty()) {
            const long n = libssh2_channel_write(ch, to.data(), to.size());
            if (n > 0) to.erase(0, n), any = true;
            else if (n < 0 && n != LIBSSH2_ERROR_EAGAIN) { lost = true; break; }
        } else if (in_end && !eof_sent) eof_sent = libssh2_channel_send_eof(ch) != LIBSSH2_ERROR_EAGAIN;
        if (pty) {
            int r, w;
            os::tty_winsize(&r, &w);
            if ((r != rows || w != cols) && libssh2_channel_request_pty_size_ex(ch, w, r, 0, 0) != LIBSSH2_ERROR_EAGAIN) rows = r, cols = w;
        }
        if (ss.pump()) any = true;
        if (!ss.alive(heard)) { lost = true; break; }
        const uint64_t now = os::micros();
        if (any) { busy = now; continue; }
        // A key wakes this at once. The network can't, so it's looked at often while something is going on.
        fd_set r;
        FD_ZERO(&r); FD_SET(c.fd, &r);
        struct timeval tv = {0, 0};
        if (select(c.fd + 1, &r, nullptr, nullptr, &tv) > 0) { heard = now; busy = now; if (libssh2_session_block_directions(c.s) & LIBSSH2_SESSION_BLOCK_INBOUND) continue; }
        os::wait_change(now - busy < 500000 ? 3 : 15);
    }
    if (raw) os::tty_setattr(was);
    const bool asked = quit;
    if (lost) {
        os::eprintf("%s\n", !ss.alive(heard) ? ("Timeout, server " + c.o.host + " not responding.").c_str() : c.why().c_str());
    } else if (asked) eprintf("Connection to %s closed.\n", c.o.host.c_str());
    else if (!stop()) {
        c.run([&] { return libssh2_channel_close(ch); }, 3000);
        c.run([&] { return libssh2_channel_wait_closed(ch); }, 3000);
        st = libssh2_channel_get_exit_status(ch);
        char *sig = nullptr;
        libssh2_channel_get_exit_signal(ch, &sig, nullptr, nullptr, nullptr, nullptr, nullptr);
        if (sig) { const int n = os::sig::number(sig); st = 128 + (n > 0 ? n : 1); libssh2_free(c.s, sig); }
        if (pty && !c.o.quiet) eprintf("Connection to %s closed.\n", c.o.host.c_str());
    }
    c.run([&] { return libssh2_channel_free(ch); }, 1000);
    return st;
}

DCMD(ssh, 40, "OpenSSH-style remote login client")
{
    Conn c;
    std::string cfg;
    bool no_command = false, no_stdin = false;
    int tty = 0, i = 1;
    bool have = false;
    for (; i < argc; i++) {
        const char *a = argv[i];
        if (a[0] != '-' || !a[1]) {
            if (have) break;
            parse_target(a, &c.o);
            have = true;
            continue;
        }
        if (!strcmp(a, "--")) { i++; if (!have && i < argc) { parse_target(argv[i++], &c.o); have = true; } break; }
        if (!strcmp(a, "-V")) { os::printf("Tandem_1.0 SSH, libssh2 %s\n", libssh2_version(0)); return 0; }
        if (!strcmp(a, "--help") || !strcmp(a, "-h")) { os::printf("%s", USAGE); return 0; }
        for (const char *p = a + 1; *p; p++) {
            const char *v = nullptr;
            if (strchr("iFopLlJDRWEBbcemSwQ", *p)) {
                v = p[1] ? p + 1 : i + 1 < argc ? argv[++i] : nullptr;
                if (!v) { eprintf("option requires an argument -- %c\n%s", *p, USAGE); return 255; }
            }
            const int k = ssh_option(*p, v, &c.o, &cfg, "ssh");
            if (k < 0) return 255;
            if (!k) switch (*p) {
                case 'p': { c.o.port = 0; std::string err; if (!c.o.set(std::string("Port=") + v, &err)) { eprintf("Bad port '%s'\n", v); return 255; } break; }
                case 'l': c.o.user = v; break;
                case 'L': { Forward f; if (!parse_forward(v, &f)) { eprintf("Bad local forwarding specification '%s'\n", v); return 255; } c.o.forwards.push_back(f); break; }
                case 't': tty++; break;
                case 'T': tty = -1; break;
                case 'N': no_command = true; break;
                case 'n': no_stdin = true; break;
                case 'a': case 'x': case 'k': case 'e': case 'm': break;   // nothing to turn off here
                default: eprintf("ssh: -%c isn't supported here\n%s", *p, USAGE); return 255;
            }
            if (v) break;
        }
    }
    if (!have || c.o.alias.empty()) { eprintf("%s", USAGE); return 255; }
    std::string cmd;
    for (; i < argc; i++) cmd += (cmd.empty() ? "" : " ") + std::string(argv[i]);
    if (!cmd.empty()) c.o.command = cmd;
    if (!ssh_settle(&c.o, cfg)) return 255;
    if (no_stdin) os::set(0, nullptr);
    if (!c.open()) return stop() ? 130 : 255;
    Session ss(c);
    if (!ss.listen_all() && no_command) return 255;
    if (no_command) {
        uint64_t heard = os::micros();
        while (!stop()) {
            if (ss.pump()) { heard = os::micros(); continue; }
            fd_set r;
            FD_ZERO(&r); FD_SET(c.fd, &r);
            struct timeval tv = {0, 0};
            if (select(c.fd + 1, &r, nullptr, nullptr, &tv) > 0) {
                heard = os::micros();
                int k;   // no channel is there to read from: the messages about the connection itself are taken in here
                while ((k = ssh2_transport_read(c.s)) > 0) {}
                if (k < 0 && k != LIBSSH2_ERROR_EAGAIN) { eprintf("Connection to %s closed by remote host.\n", c.o.host.c_str()); return 255; }
            }
            if (!ss.alive(heard)) { eprintf("Timeout, server %s not responding.\n", c.o.host.c_str()); return 255; }
            os::wait_change(10);
        }
        return 130;
    }
    const bool pty = tty < 0 ? false : tty > 1 || c.o.tty == "force" ? true : (tty == 1 || c.o.tty == "yes" || (c.o.tty == "auto" && c.o.command.empty())) && os::isatty(0);
    if (!pty && c.o.command.empty() && os::isatty(0) && tty >= 0) eprintf("Pseudo-terminal will not be allocated because stdin is not a terminal.\n");
    const int st = shell(c, ss, pty);
    return stop() ? 130 : st;
}
