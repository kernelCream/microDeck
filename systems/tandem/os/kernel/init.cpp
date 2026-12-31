#include "init.h"
#include "os.h"
#include "vfs.h"
#include "users.h"
#include "procfs.h"
#include "port.h"
#include "util.h"
#include "shell/shell.h"
#include "net.h"
#include <string.h>
#include <time.h>

namespace init {

std::string read_secret(const char *prompt)
{
    os::Termios t = os::tty_getattr(), q = t;
    q.echo = false;
    os::tty_setattr(q);
    os::write(1, prompt, strlen(prompt));
    std::string s;
    char c;
    for (;;) {
        long k = os::read(0, &c, 1);
        if (k <= 0 || c == '\n') break;
        s += c;
    }
    os::tty_setattr(t);
    os::write(1, "\n", 1);
    return s;
}

static std::string read_line(const char *prompt)
{
    os::write(1, prompt, strlen(prompt));
    std::string s;
    char c;
    for (;;) {
        long k = os::read(0, &c, 1);
        if (k <= 0) return s.empty() ? std::string("\x04") : s;
        if (c == '\n') break;
        s += c;
    }
    return s;
}

static std::string tty_short() { return vfs::basename(os::tty_name()); }
static std::string issue()
{
    std::string d;
    vfs::read_file("/etc/issue", &d);
    std::string o;
    for (size_t i = 0; i < d.size(); i++) {
        if (d[i] == '\\' && i + 1 < d.size()) {
            char c = d[++i];
            if (c == 'n') o += procfs::hostname();
            else if (c == 'l') o += tty_short();
            else if (c == 's') o += "tandem";
            else if (c == 'r') o += os::KERNEL_RELEASE;
            else if (c == 'm') o += "xtensa";
            else { o += '\\'; o += c; }
            continue;
        }
        o += d[i];
    }
    return o;
}

static void first_setup()
{
    os::printf("\n\033[1mWelcome to Tandem.\033[0m\n\n"
               "This is the first boot. The account \033[1m%s\033[0m needs a password.\n"
               "It is stored as a SHA-512 hash in /etc/shadow, like any Linux system,\n"
               "and it is also the password for sudo.\n\n", users::DEFAULT_USER);
    for (;;) {
        std::string a = read_secret("New password: ");
        if (a.empty()) { os::printf("No password supplied\n"); continue; }
        std::string b = read_secret("Retype new password: ");
        if (a != b) { os::printf("Sorry, passwords do not match.\n"); continue; }
        users::AsRoot r;
        if (users::set_password(users::DEFAULT_USER, a) == 0) {
            os::printf("passwd: password updated successfully\n\n");
            return;
        }
        os::printf("passwd: Authentication token manipulation error\n");
    }
}

int run_session(const std::string &name, bool login_shell, const std::string *cmd)
{
    users::User u;
    if (!users::by_name(name, &u)) {
        os::eprintf("init: no such user %s\n", name.c_str());
        return 1;
    }
    std::string sh = vfs::basename(u.shell.empty() ? "/bin/bash" : u.shell);
    if (sh == "nologin" || sh == "false") {
        os::printf("This account is currently not available.\n");
        return 1;
    }
    std::vector<std::string> args;
    args.push_back(login_shell ? "-" + sh : sh);
    if (cmd) { args.push_back("-c"); args.push_back(*cmd); }
    int pid = os::spawn(sh, login_shell ? "-" + sh : sh, 20 * 1024, 0, [args]() {
        std::vector<std::string> a = args;
        std::vector<char *> av;
        for (auto &s : a) av.push_back(&s[0]);
        av.push_back(nullptr);
        return sh::shell_main((int)a.size(), av.data());
    }, [&](os::Proc *p) {
        users::become(p, u, true);
        p->cwd = vfs::isdir(u.home) ? u.home : "/";
        p->sid = p->pid;
        p->umask = 022;
        p->fd[0] = p->fd[1] = p->fd[2] = os::tty();
    });
    if (pid < 0) return 1;
    os::tty_set_fg(pid);
    os::WaitResult r;
    int st = 0;
    for (;;) {
        int w = os::wait(pid, &r, false, false);
        if (w == pid) { st = r.status; break; }
        if (w < 0) break;
    }
    os::tty_set_fg(os::self()->pid == 1 ? 1 : os::self()->pgid);   // back to whoever logs people in here
    os::Termios t;   // sane terminal settings for the next login
    os::tty_setattr(t);
    // a session's background jobs die with it (SIGHUP), as on Linux
    os::proc_lock();
    std::vector<int> left;
    for (int p : os::pids()) {
        os::Proc *q = os::find(p);
        if (q && q->sid == pid) left.push_back(p);
    }
    os::proc_unlock();
    for (int p : left) os::kill(p, os::sig::HUP);
    return st;
}

int login_session(bool show_issue)
{
    if (show_issue) os::printf("\n%s", issue().c_str());
    if (users::needs_setup()) first_setup();
    for (int tries = 0;; tries++) {
        std::string host = procfs::hostname();
        std::string user = read_line((host + " login: ").c_str());
        if (user == "\x04") { os::printf("\n"); return 0; }
        user = util::trim(user);
        if (user.empty()) continue;
        users::User u;
        bool known = users::by_name(user, &u);
        bool ok = false;
        if (known && !users::has_password(user)) {
            users::Shadow s;
            ok = users::get_shadow(user, &s) && s.hash.empty();   // an empty field: no password needed
            if (!ok) read_secret("Password: ");
        } else {
            std::string pw = read_secret("Password: ");
            ok = known && users::check_password(user, pw);
        }
        if (!ok) {
            users::auth_log(("login[" + std::to_string(os::self()->pid) + "]").c_str(), "FAILED LOGIN (%d) on '%s' FOR '%s', Authentication failure", tries + 1, os::tty_name().c_str(), known ? user.c_str() : "UNKNOWN");
            users::record_failure(known ? user : "UNKNOWN", tty_short());
            os::sleep_ms(2000);
            os::printf("\nLogin incorrect\n");
            continue;
        }
        users::auth_log(("login[" + std::to_string(os::self()->pid) + "]").c_str(), "pam_unix(login:session): session opened for user %s(uid=%d) by LOGIN(uid=0)", user.c_str(), u.uid);
        std::string last = users::last_login(user);
        users::record_login(user, tty_short(), "");
        if (!last.empty()) {
            auto f = util::split(last, ' ');
            time_t t = f.size() > 3 ? (time_t)atoll(f[3].c_str()) : 0;
            char b[64] = "";
            struct tm tm;
            localtime_r(&t, &tm);
            strftime(b, sizeof b, "%a %b %e %H:%M:%S %Y", &tm);
            os::printf("Last login: %s on %s\n", b, f.size() > 1 ? f[1].c_str() : "tty1");
        }
        std::string motd;
        if (vfs::read_file("/etc/motd", &motd) == 0 && !vfs::exists(u.home + "/.hushlogin")) os::out(motd);
        os::flush();
        int st = run_session(user, true, nullptr);
        users::record_logout(user);
        return st;
    }
}

int boot(const std::string &user, const std::string *cmd)
{
    vfs::init();
    users::first_boot();
    net::start();
    os::dmesg_log("tandem: userland started");
    if (!user.empty()) return run_session(user, cmd == nullptr, cmd);
    for (;;) {
        login_session(true);
        os::printf("\033[H\033[2J");
        os::flush();
    }
}

}  // namespace init
