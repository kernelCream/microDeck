#include "users.h"
#include "vfs.h"
#include "hash.h"
#include "procfs.h"
#include <string.h>
#include <stdlib.h>
#include <time.h>
#include <algorithm>
#include <stdarg.h>
#include <stdio.h>

namespace users {

const char *const DEFAULT_USER = "dark116";

AsRoot::AsRoot()
{
    os::Proc *p = os::self();
    euid = p->euid, egid = p->egid;
    p->euid = 0, p->egid = 0;
}
AsRoot::~AsRoot()
{
    os::Proc *p = os::self();
    p->euid = euid, p->egid = egid;
}

static std::vector<std::string> split(const std::string &s, char c)
{
    std::vector<std::string> v;
    size_t i = 0;
    for (;;) {
        size_t j = s.find(c, i);
        v.push_back(s.substr(i, j == std::string::npos ? std::string::npos : j - i));
        if (j == std::string::npos) break;
        i = j + 1;
    }
    return v;
}

static std::vector<std::string> lines_of(const char *path)
{
    std::string d;
    AsRoot r;
    vfs::read_file(path, &d);
    std::vector<std::string> v;
    size_t i = 0;
    while (i < d.size()) {
        size_t j = d.find('\n', i);
        if (j == std::string::npos) j = d.size();
        if (j > i) v.push_back(d.substr(i, j - i));
        i = j + 1;
    }
    return v;
}

static int write_lines(const char *path, const std::vector<std::string> &v, unsigned mode)
{
    std::string d;
    for (auto &l : v) d += l + "\n";
    AsRoot r;
    return vfs::write_file(path, d, false, mode);
}

static bool parse_user(const std::string &l, User *u)
{
    auto f = split(l, ':');
    if (f.size() < 7) return false;
    u->name = f[0], u->pw = f[1], u->uid = atoi(f[2].c_str()), u->gid = atoi(f[3].c_str());
    u->gecos = f[4], u->home = f[5], u->shell = f[6];
    return true;
}
static std::string user_line(const User &u)
{
    return u.name + ":" + (u.pw.empty() ? "x" : u.pw) + ":" + std::to_string(u.uid) + ":" + std::to_string(u.gid) + ":" + u.gecos + ":" + u.home + ":" + u.shell;
}
static bool parse_group(const std::string &l, Group *g)
{
    auto f = split(l, ':');
    if (f.size() < 3) return false;
    g->name = f[0], g->pw = f[1], g->gid = atoi(f[2].c_str());
    g->members.clear();
    if (f.size() > 3 && !f[3].empty()) g->members = split(f[3], ',');
    return true;
}
static std::string group_line(const Group &g)
{
    std::string m;
    for (size_t i = 0; i < g.members.size(); i++) m += (i ? "," : "") + g.members[i];
    return g.name + ":" + (g.pw.empty() ? "x" : g.pw) + ":" + std::to_string(g.gid) + ":" + m;
}

std::vector<User> all_users()
{
    std::vector<User> v;
    for (auto &l : lines_of("/etc/passwd")) {
        User u;
        if (parse_user(l, &u)) v.push_back(u);
    }
    return v;
}
std::vector<Group> all_groups()
{
    std::vector<Group> v;
    for (auto &l : lines_of("/etc/group")) {
        Group g;
        if (parse_group(l, &g)) v.push_back(g);
    }
    return v;
}
bool by_name(const std::string &n, User *u)
{
    for (auto &x : all_users())
        if (x.name == n) { *u = x; return true; }
    return false;
}
bool by_uid(int uid, User *u)
{
    for (auto &x : all_users())
        if (x.uid == uid) { *u = x; return true; }
    return false;
}
bool group_by_name(const std::string &n, Group *g)
{
    for (auto &x : all_groups())
        if (x.name == n) { *g = x; return true; }
    return false;
}
bool group_by_gid(int gid, Group *g)
{
    for (auto &x : all_groups())
        if (x.gid == gid) { *g = x; return true; }
    return false;
}
std::vector<int> groups_of(const std::string &user, int primary)
{
    std::vector<int> v;
    if (primary >= 0) v.push_back(primary);
    for (auto &g : all_groups())
        for (auto &m : g.members)
            if (m == user && std::find(v.begin(), v.end(), g.gid) == v.end()) v.push_back(g.gid);
    return v;
}
std::string uname(int uid)
{
    User u;
    return by_uid(uid, &u) ? u.name : std::to_string(uid);
}
std::string gname(int gid)
{
    Group g;
    return group_by_gid(gid, &g) ? g.name : std::to_string(gid);
}
static bool numeric(const std::string &s)
{
    if (s.empty()) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}
int parse_uid(const std::string &s)
{
    if (numeric(s)) return atoi(s.c_str());
    User u;
    return by_name(s, &u) ? u.uid : -1;
}
int parse_gid(const std::string &s)
{
    if (numeric(s)) return atoi(s.c_str());
    Group g;
    return group_by_name(s, &g) ? g.gid : -1;
}

// ---------------------------------------------------------------- shadow
static long today()
{
    time_t t = time(nullptr);
    return t > 1600000000 ? (long)(t / 86400) : 0;
}

static bool parse_shadow(const std::string &l, Shadow *s)
{
    auto f = split(l, ':');
    if (f.size() < 2) return false;
    s->name = f[0], s->hash = f[1];
    s->lastchg = f.size() > 2 ? atol(f[2].c_str()) : 0;
    s->min = f.size() > 3 ? atol(f[3].c_str()) : 0;
    s->max = f.size() > 4 && !f[4].empty() ? atol(f[4].c_str()) : 99999;
    s->warn = f.size() > 5 && !f[5].empty() ? atol(f[5].c_str()) : 7;
    s->rest.clear();
    for (size_t i = 6; i < f.size(); i++) s->rest += ":" + f[i];
    if (f.size() <= 6) s->rest = ":::";
    return true;
}
static std::string shadow_line(const Shadow &s)
{
    return s.name + ":" + s.hash + ":" + (s.lastchg ? std::to_string(s.lastchg) : "") + ":" + std::to_string(s.min) + ":" +
           std::to_string(s.max) + ":" + std::to_string(s.warn) + s.rest;
}

bool get_shadow(const std::string &user, Shadow *s)
{
    for (auto &l : lines_of("/etc/shadow"))
        if (parse_shadow(l, s) && s->name == user) return true;
    return false;
}

bool check_password(const std::string &user, const std::string &pw)
{
    Shadow s;
    if (!get_shadow(user, &s)) return false;
    if (s.hash.empty()) return true;   // an empty password field means no password
    if (s.hash[0] == '!' || s.hash[0] == '*') return false;
    return hash::crypt_check(pw, s.hash);
}

bool has_password(const std::string &user)
{
    Shadow s;
    return get_shadow(user, &s) && !s.hash.empty() && s.hash[0] != '!' && s.hash[0] != '*';
}

static int update_shadow(const std::string &user, const std::function<void(Shadow &)> &fn, bool create)
{
    auto ls = lines_of("/etc/shadow");
    bool found = false;
    for (auto &l : ls) {
        Shadow s;
        if (parse_shadow(l, &s) && s.name == user) {
            fn(s);
            l = shadow_line(s);
            found = true;
        }
    }
    if (!found) {
        if (!create) return -ENOENT;
        Shadow s;
        s.name = user;
        s.hash = "!";
        s.lastchg = today();
        fn(s);
        ls.push_back(shadow_line(s));
    }
    int e = write_lines("/etc/shadow", ls, 0640);
    AsRoot r;
    vfs::chmod("/etc/shadow", 0640);
    vfs::chown("/etc/shadow", 0, 42);
    return e;
}

int set_password(const std::string &user, const std::string &pw)
{
    std::string h = hash::crypt_sha512(pw, "$6$" + hash::random_salt(16));
    return update_shadow(user, [&](Shadow &s) { s.hash = h; s.lastchg = today(); }, true);
}

int lock_password(const std::string &user, bool lock)
{
    return update_shadow(user, [&](Shadow &s) {
        if (lock && (s.hash.empty() || s.hash[0] != '!')) s.hash = "!" + s.hash;
        if (!lock && !s.hash.empty() && s.hash[0] == '!') s.hash = s.hash.substr(1);
    }, false);
}

bool may_sudo(const std::string &user)
{
    if (user == "root") return true;
    User u;
    if (!by_name(user, &u)) return false;
    auto gids = groups_of(user, u.gid);
    std::vector<std::string> ls = lines_of("/etc/sudoers");
    // also /etc/sudoers.d/*
    std::vector<std::string> extra;
    {
        AsRoot r;
        vfs::list("/etc/sudoers.d", extra);
    }
    for (auto &f : extra) {
        if (f.find('.') != std::string::npos || f.back() == '~') continue;
        auto more = lines_of(("/etc/sudoers.d/" + f).c_str());
        ls.insert(ls.end(), more.begin(), more.end());
    }
    for (auto &l : ls) {
        size_t i = l.find_first_not_of(" \t");
        if (i == std::string::npos || l[i] == '#') continue;
        std::string who = l.substr(i, l.find_first_of(" \t", i) - i);
        if (who == "Defaults" || who.empty()) continue;
        if (who[0] == '%') {
            int g = parse_gid(who.substr(1));
            if (g >= 0 && std::find(gids.begin(), gids.end(), g) != gids.end()) return true;
        } else if (who == user) return true;
    }
    return false;
}

// ---------------------------------------------------------------- account management
int next_uid()
{
    int m = 999;
    for (auto &u : all_users())
        if (u.uid >= 1000 && u.uid < 60000 && u.uid > m) m = u.uid;
    return m + 1;
}
int next_gid()
{
    int m = 999;
    for (auto &g : all_groups())
        if (g.gid >= 1000 && g.gid < 60000 && g.gid > m) m = g.gid;
    return m + 1;
}

static void copy_skel(const std::string &home, int uid, int gid)
{
    std::vector<std::string> names;
    if (vfs::list("/etc/skel", names)) return;
    for (auto &n : names) {
        std::string d;
        if (vfs::read_file("/etc/skel/" + n, &d) == 0) {
            vfs::write_file(home + "/" + n, d);
            vfs::chown(home + "/" + n, uid, gid);
        }
    }
}

int add_group(const std::string &name, int gid)
{
    Group g;
    if (group_by_name(name, &g)) return -EEXIST;
    if (gid < 0) gid = next_gid();
    if (group_by_gid(gid, &g)) return -EEXIST;
    auto ls = lines_of("/etc/group");
    g = Group();
    g.name = name, g.gid = gid;
    ls.push_back(group_line(g));
    return write_lines("/etc/group", ls, 0644);
}

int del_group(const std::string &name)
{
    auto ls = lines_of("/etc/group");
    size_t n = ls.size();
    ls.erase(std::remove_if(ls.begin(), ls.end(), [&](const std::string &l) { Group g; return parse_group(l, &g) && g.name == name; }), ls.end());
    if (ls.size() == n) return -ENOENT;
    return write_lines("/etc/group", ls, 0644);
}

int add_to_group(const std::string &user, const std::string &group)
{
    auto ls = lines_of("/etc/group");
    bool found = false;
    for (auto &l : ls) {
        Group g;
        if (!parse_group(l, &g) || g.name != group) continue;
        found = true;
        if (std::find(g.members.begin(), g.members.end(), user) == g.members.end()) g.members.push_back(user);
        l = group_line(g);
    }
    if (!found) return -ENOENT;
    return write_lines("/etc/group", ls, 0644);
}

int set_groups(const std::string &user, const std::vector<std::string> &groups)
{
    for (auto &gn : groups) {
        Group g;
        if (!group_by_name(gn, &g)) return -ENOENT;
    }
    auto ls = lines_of("/etc/group");
    for (auto &l : ls) {
        Group g;
        if (!parse_group(l, &g)) continue;
        g.members.erase(std::remove(g.members.begin(), g.members.end(), user), g.members.end());
        if (std::find(groups.begin(), groups.end(), g.name) != groups.end()) g.members.push_back(user);
        l = group_line(g);
    }
    return write_lines("/etc/group", ls, 0644);
}

int add_user(const User &in, bool create_home, const std::vector<std::string> &extra)
{
    User u = in, tmp;
    if (by_name(u.name, &tmp)) return -EEXIST;
    if (u.uid < 0) u.uid = next_uid();
    if (by_uid(u.uid, &tmp)) return -EEXIST;
    if (u.gid < 0) {
        // a group of the same name, like Debian's USERGROUPS_ENAB
        Group g;
        if (!group_by_name(u.name, &g)) {
            int gid = u.uid;
            if (group_by_gid(gid, &g)) gid = next_gid();
            int e = add_group(u.name, gid);
            if (e) return e;
            u.gid = gid;
        } else u.gid = g.gid;
    }
    if (u.home.empty()) u.home = "/home/" + u.name;
    if (u.shell.empty()) u.shell = "/bin/bash";
    u.pw = "x";
    auto ls = lines_of("/etc/passwd");
    ls.push_back(user_line(u));
    int e = write_lines("/etc/passwd", ls, 0644);
    if (e) return e;
    update_shadow(u.name, [](Shadow &) {}, true);
    for (auto &g : extra) add_to_group(u.name, g);
    if (create_home) {
        AsRoot r;
        vfs::mkdir(u.home, 0750);
        vfs::chown(u.home, u.uid, u.gid);
        copy_skel(u.home, u.uid, u.gid);
    }
    return 0;
}

int del_user(const std::string &name, bool remove_home)
{
    User u;
    if (!by_name(name, &u)) return -ENOENT;
    auto ls = lines_of("/etc/passwd");
    ls.erase(std::remove_if(ls.begin(), ls.end(), [&](const std::string &l) { User x; return parse_user(l, &x) && x.name == name; }), ls.end());
    int e = write_lines("/etc/passwd", ls, 0644);
    if (e) return e;
    auto sh = lines_of("/etc/shadow");
    sh.erase(std::remove_if(sh.begin(), sh.end(), [&](const std::string &l) { Shadow s; return parse_shadow(l, &s) && s.name == name; }), sh.end());
    write_lines("/etc/shadow", sh, 0640);
    set_groups(name, {});
    // its own group goes too when nobody else uses it
    Group g;
    if (group_by_name(name, &g) && g.members.empty()) del_group(name);
    if (remove_home) {
        AsRoot r;
        std::function<void(const std::string &)> rm = [&](const std::string &p) {
            vfs::Stat st;
            if (vfs::lstat(p, &st)) return;
            if (st.isdir()) {
                std::vector<std::string> k;
                vfs::list(p, k);
                for (auto &c : k) rm(p + "/" + c);
                vfs::rmdir(p);
            } else vfs::unlink(p);
        };
        rm(u.home);
    }
    return 0;
}

int mod_user(const std::string &name, const User &c)
{
    auto ls = lines_of("/etc/passwd");
    bool found = false;
    for (auto &l : ls) {
        User u;
        if (!parse_user(l, &u) || u.name != name) continue;
        found = true;
        if (!c.name.empty()) u.name = c.name;
        if (c.uid >= 0) u.uid = c.uid;
        if (c.gid >= 0) u.gid = c.gid;
        if (!c.gecos.empty()) u.gecos = c.gecos;
        if (!c.home.empty()) u.home = c.home;
        if (!c.shell.empty()) u.shell = c.shell;
        l = user_line(u);
    }
    if (!found) return -ENOENT;
    return write_lines("/etc/passwd", ls, 0644);
}

void become(os::Proc *p, const User &u, bool reset_env)
{
    p->uid = p->euid = u.uid;
    p->gid = p->egid = u.gid;
    p->groups = groups_of(u.name, u.gid);
    if (reset_env) {
        std::string term = p->getenv("TERM");
        p->env.clear();
        p->setenv("TERM", term.empty() ? "xterm-256color" : term);
        p->setenv("PATH", u.uid == 0 ? "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"
                                     : "/usr/local/bin:/usr/bin:/bin:/usr/local/games:/usr/games");
        std::string tz;
        vfs::read_file("/etc/TZ", &tz);
        while (!tz.empty() && (tz.back() == '\n' || tz.back() == ' ')) tz.pop_back();
        if (!tz.empty()) p->setenv("TZ", tz);
        p->setenv("LANG", "C.UTF-8");
    }
    p->setenv("HOME", u.home);
    p->setenv("USER", u.name);
    p->setenv("LOGNAME", u.name);
    p->setenv("SHELL", u.shell);
}

// ---------------------------------------------------------------- login records
void record_login(const std::string &user, const std::string &tty, const std::string &from)
{
    AsRoot r;
    char b[160];
    snprintf(b, sizeof b, "%s %s %s %lld 0\n", user.c_str(), tty.c_str(), from.empty() ? "-" : from.c_str(), (long long)time(nullptr));
    vfs::write_file("/var/log/wtmp", b, true, 0664);
}
void record_logout(const std::string &user)
{
    AsRoot r;
    char b[96];
    snprintf(b, sizeof b, "%s - - %lld 1\n", user.c_str(), (long long)time(nullptr));
    vfs::write_file("/var/log/wtmp", b, true, 0664);
}
std::string last_login(const std::string &user)
{
    std::string d;
    AsRoot r;
    vfs::read_file("/var/log/wtmp", &d);
    std::string best;
    size_t i = 0;
    while (i < d.size()) {
        size_t j = d.find('\n', i);
        if (j == std::string::npos) j = d.size();
        std::string l = d.substr(i, j - i);
        auto f = split(l, ' ');
        if (f.size() >= 5 && f[0] == user && f[4] == "0") best = l;
        i = j + 1;
    }
    return best;
}

// ---------------------------------------------------------------- logs
void syslog(const char *file, const char *prog, const std::string &msg)
{
    time_t t = time(nullptr);
    struct tm tm;
    localtime_r(&t, &tm);
    char ts[32];
    strftime(ts, sizeof ts, "%b %e %H:%M:%S", &tm);
    std::string host = procfs::hostname();
    std::string line = std::string(ts) + " " + host + " " + prog + ": " + msg + "\n";
    AsRoot r;
    if (!vfs::exists(file)) {
        vfs::write_file(file, "", false, 0640);
        vfs::chown(file, 0, 4);   // group adm may read the logs
    }
    vfs::write_file(file, line, true, 0640);
}

void auth_log(const char *prog, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    std::string m = os::vformat(fmt, ap);
    va_end(ap);
    syslog("/var/log/auth.log", prog, m);
}

void record_failure(const std::string &user, const std::string &tty)
{
    AsRoot r;
    char b[160];
    snprintf(b, sizeof b, "%s %s - %lld 2\n", user.c_str(), tty.c_str(), (long long)time(nullptr));
    if (!vfs::exists("/var/log/btmp")) vfs::write_file("/var/log/btmp", "", false, 0600);
    vfs::write_file("/var/log/btmp", b, true, 0600);
}

// ---------------------------------------------------------------- first boot
static void put(const char *path, const std::string &data, unsigned mode, int uid = 0, int gid = 0, bool overwrite = false)
{
    AsRoot r;
    if (!overwrite && vfs::exists(path)) return;
    vfs::write_file(path, data, false, mode);
    vfs::chmod(path, mode);
    vfs::chown(path, uid, gid);
}

static const char *BASHRC =
    "# ~/.bashrc: executed by bash for interactive shells.\n"
    "\n"
    "# If not running interactively, don't do anything\n"
    "case $- in\n"
    "    *i*) ;;\n"
    "      *) return;;\n"
    "esac\n"
    "\n"
    "HISTCONTROL=ignoreboth\n"
    "HISTSIZE=1000\n"
    "HISTFILESIZE=2000\n"
    "\n"
    "if [ \"$(id -u)\" -eq 0 ]; then\n"
    "    PS1='\\[\\033[01;31m\\]\\u@\\h\\[\\033[00m\\]:\\[\\033[01;34m\\]\\w\\[\\033[00m\\]# '\n"
    "else\n"
    "    PS1='\\[\\033[01;32m\\]\\u@\\h\\[\\033[00m\\]:\\[\\033[01;34m\\]\\w\\[\\033[00m\\]\\$ '\n"
    "fi\n"
    "\n"
    "alias ls='ls --color=auto'\n"
    "alias grep='grep --color=auto'\n"
    "alias ll='ls -alF'\n"
    "alias la='ls -A'\n"
    "alias l='ls -CF'\n"
    "\n"
    "if [ -f ~/.bash_aliases ]; then\n"
    "    . ~/.bash_aliases\n"
    "fi\n";

static const char *PROFILE =
    "# ~/.profile: executed by the command interpreter for login shells.\n"
    "if [ -n \"$BASH_VERSION\" ]; then\n"
    "    if [ -f \"$HOME/.bashrc\" ]; then\n"
    "        . \"$HOME/.bashrc\"\n"
    "    fi\n"
    "fi\n"
    "\n"
    "if [ -d \"$HOME/bin\" ] ; then\n"
    "    PATH=\"$HOME/bin:$PATH\"\n"
    "fi\n"
    "if [ -d \"$HOME/.local/bin\" ] ; then\n"
    "    PATH=\"$HOME/.local/bin:$PATH\"\n"
    "fi\n";

void first_boot()
{
    put("/etc/passwd",
        "root:x:0:0:root:/root:/bin/bash\n"
        "daemon:x:1:1:daemon:/usr/sbin:/usr/sbin/nologin\n"
        "nobody:x:65534:65534:nobody:/nonexistent:/usr/sbin/nologin\n"
        "dark116:x:1000:1000:dark116,,,:/home/dark116:/bin/bash\n", 0644);
    put("/etc/group",
        "root:x:0:\ndaemon:x:1:\nadm:x:4:dark116\ntty:x:5:\ndialout:x:20:dark116\nsudo:x:27:dark116\naudio:x:29:dark116\n"
        "video:x:44:dark116\nshadow:x:42:\nplugdev:x:46:dark116\nstaff:x:50:\nusers:x:100:dark116\nnetdev:x:106:dark116\n"
        "nogroup:x:65534:\ndark116:x:1000:\n", 0644);
    put("/etc/shadow", "root:!:0:0:99999:7:::\ndaemon:*:0:0:99999:7:::\nnobody:*:0:0:99999:7:::\ndark116:!:0:0:99999:7:::\n", 0640, 0, 42);
    put("/etc/sudoers",
        "# /etc/sudoers: who may run commands as root with sudo.\n"
        "Defaults\tenv_reset\n"
        "\n"
        "root\tALL=(ALL:ALL) ALL\n"
        "\n"
        "# Members of group sudo may execute any command\n"
        "%sudo\tALL=(ALL:ALL) ALL\n", 0440);
    {
        AsRoot r;
        vfs::mkdir("/etc/sudoers.d", 0750);
        vfs::mkdir("/etc/skel", 0755);
    }
    put("/etc/hostname", "dark116\n", 0644);
    put("/etc/hosts", "127.0.0.1\tlocalhost\n127.0.1.1\tdark116\n\n::1\tlocalhost ip6-localhost ip6-loopback\n", 0644);
    put("/etc/os-release",
        "PRETTY_NAME=\"dark116 OS 1.0\"\nNAME=\"dark116 OS\"\nVERSION_ID=\"1.0\"\nVERSION=\"1.0\"\nID=dark116\n"
        "HARDWARE=\"M5Stack Cardputer ADV (ESP32-S3) + CYD (ESP32)\"\n", 0644, 0, 0, true);
    put("/etc/issue", "dark116 OS 1.0 \\n \\l\n\n", 0644);
    put("/etc/motd",
        "\n"
        "The programs included with dark116 OS are free software.\n"
        "Type 'help' to see the shell builtins and 'ls /bin' for every command;\n"
        "'man <command>' explains each one.\n"
        "\n", 0644);
    put("/etc/shells", "# /etc/shells: valid login shells\n/bin/sh\n/bin/bash\n/usr/bin/bash\n/bin/dash\n", 0644);
    put("/etc/profile",
        "# /etc/profile: system-wide .profile file for the Bourne shell and compatibles.\n"
        "if [ \"$(id -u)\" -eq 0 ]; then\n"
        "  PATH=\"/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin\"\n"
        "else\n"
        "  PATH=\"/usr/local/bin:/usr/bin:/bin:/usr/local/games:/usr/games\"\n"
        "fi\n"
        "export PATH\n"
        "umask 022\n", 0644);
    put("/etc/skel/.bashrc", BASHRC, 0644);
    put("/etc/skel/.profile", PROFILE, 0644);
    put("/etc/skel/.bash_logout", "# ~/.bash_logout: executed by bash when login shell exits.\nclear\n", 0644);
    put("/root/.bashrc", BASHRC, 0644);
    put("/root/.profile", PROFILE, 0644);
    {
        AsRoot r;
        if (!vfs::exists("/home/dark116")) {
            vfs::mkdir("/home/dark116", 0750);
            vfs::chown("/home/dark116", 1000, 1000);
            copy_skel("/home/dark116", 1000, 1000);
        }
    }
}

bool needs_setup()
{
    Shadow s;
    return get_shadow(DEFAULT_USER, &s) && s.hash == "!";
}

}  // namespace users
