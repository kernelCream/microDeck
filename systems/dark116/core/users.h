// Accounts: /etc/passwd, /etc/group, /etc/shadow (SHA-512 crypt), sudoers, and first-boot setup.
#pragma once
#include "os.h"
#include <string>
#include <vector>

namespace users {

struct User { std::string name, pw, gecos, home, shell; int uid = -1, gid = -1; };
struct Group { std::string name, pw; int gid = -1; std::vector<std::string> members; };
struct Shadow { std::string name, hash; long lastchg = 0, min = 0, max = 99999, warn = 7; std::string rest; };

bool by_name(const std::string &n, User *u);
bool by_uid(int uid, User *u);
bool group_by_name(const std::string &n, Group *g);
bool group_by_gid(int gid, Group *g);
std::vector<User> all_users();
std::vector<Group> all_groups();
std::vector<int> groups_of(const std::string &user, int primary_gid);
std::string uname(int uid);     // the name, or the number as text
std::string gname(int gid);
int parse_uid(const std::string &s);   // name or number, -1 unknown
int parse_gid(const std::string &s);

// Passwords (run with root rights internally: these are what passwd/login/su/sudo use).
bool get_shadow(const std::string &user, Shadow *s);
bool check_password(const std::string &user, const std::string &pw);
bool has_password(const std::string &user);   // false: locked/unset ("!" or "*")
int set_password(const std::string &user, const std::string &pw);   // pw "" + lock=true locks
int lock_password(const std::string &user, bool lock);
bool may_sudo(const std::string &user);       // per /etc/sudoers

// Account management (useradd/userdel/groupadd/usermod).
int add_user(const User &u, bool create_home, const std::vector<std::string> &extra_groups);
int del_user(const std::string &name, bool remove_home);
int add_group(const std::string &name, int gid);
int del_group(const std::string &name);
int add_to_group(const std::string &user, const std::string &group);
int set_groups(const std::string &user, const std::vector<std::string> &groups);   // supplementary, replaces
int mod_user(const std::string &name, const User &changes);   // fields left empty / -1 stay
int next_uid();
int next_gid();

// Make the current process run as this user (login, su). Sets ids, groups, HOME/USER/LOGNAME/SHELL.
void become(os::Proc *p, const User &u, bool reset_env);

void first_boot();             // /etc files and the home directory, when missing
bool needs_setup();            // the default user has no password yet

// Run fn with effective uid 0 (for trusted kernel tools that edit /etc/shadow).
struct AsRoot {
    int euid, egid;
    AsRoot();
    ~AsRoot();
};

// Login records (last, who): /var/log/wtmp as text lines.
void record_login(const std::string &user, const std::string &tty, const std::string &from);
void record_logout(const std::string &user);
std::string last_login(const std::string &user);

// syslog-style lines in /var/log/auth.log ("Nov 23 10:00:00 dark116 sudo: ..."), like Linux.
void auth_log(const char *prog, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
void syslog(const char *file, const char *prog, const std::string &msg);
void record_failure(const std::string &user, const std::string &tty);   // /var/log/btmp (lastb)

extern const char *const DEFAULT_USER;   // "dark116"

}  // namespace users
