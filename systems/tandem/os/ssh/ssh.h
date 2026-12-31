// The SSH client: libssh2 (third_party/libssh2) under OpenSSH's ways. ssh_conn.cpp connects, checks who the other side is
// and signs in; ssh_files.cpp is ~/.ssh: config, known_hosts, keys. The commands are cmd_ssh.cpp (ssh), cmd_scp.cpp (scp,
// sftp) and cmd_sshkey.cpp (ssh-keygen, ssh-copy-id).
#pragma once
#include "../kernel/os.h"
#include "../kernel/util.h"
#include "../kernel/vfs.h"
#include "libssh2.h"
#include "libssh2_sftp.h"
#include <functional>
#include <string>
#include <vector>

namespace ssh {

struct Forward { std::string bind = "127.0.0.1"; int port = 0; std::string host; int hport = 0; };

struct Options {
    std::string alias;                 // the name as it was typed
    std::string host, user;            // where to, and as whom
    int port = 0;                      // 0: not said yet (22)
    std::vector<std::string> keys;     // -i and IdentityFile
    bool only_keys = false;            // IdentitiesOnly
    std::string strict;                // StrictHostKeyChecking: ask, yes, accept-new, no
    std::string known;                 // UserKnownHostsFile
    int timeout = 0;                   // ConnectTimeout, seconds
    int alive = -1, alive_max = 0;     // ServerAliveInterval, ServerAliveCountMax
    std::string tty;                   // RequestTTY: yes, no, force, auto
    std::string command;               // RemoteCommand
    bool batch = false;                // BatchMode: never asks
    int verbose = 0;
    bool quiet = false;
    std::vector<Forward> forwards;     // -L
    std::string ciphers, auths;                 // PreferredAuthentications

    // "Port=2222" or "Port 2222"; what's set already stays, as in OpenSSH. False and *err: it isn't right.
    bool set(const std::string &line, std::string *err);
    bool read_config(const std::string &file, bool must, std::string *err);   // the parts for `alias`
    void finish();                     // defaults for what nobody said
};
bool parse_forward(const std::string &s, Forward *f);
// user@host, ssh://user@host:port
void parse_target(const std::string &s, Options *o);

// ---------------------------------------------------------------- ~/.ssh
std::string home_file(const std::string &name);      // "/home/deck/.ssh/<name>"
int make_dir();                                      // ~/.ssh, for its owner alone
std::string expand(const std::string &path);         // ~/x
std::string b64(const std::string &raw);
bool unb64(const std::string &text, std::string *raw);
std::string fingerprint(const std::string &blob);    // SHA256:...
std::string type_of(const std::string &blob);        // "ssh-ed25519"
std::string nice_type(const std::string &type);      // "ED25519"
std::string host_name(const std::string &host, int port);   // "[host]:port" when it isn't 22

enum class Known { NO, YES, CHANGED, REVOKED };
Known known_check(const std::string &file, const std::string &name, const std::string &blob, int *line);
std::vector<std::string> known_types(const std::string &file, const std::string &name);
int known_add(const std::string &file, const std::string &name, const std::string &blob);
int known_remove(const std::string &file, const std::string &name, std::vector<int> *lines, bool find_only = false);

struct Key {
    std::string file, text;            // the private key's file
    std::string pub;                   // the public blob; empty if it can't be told without the secret
    std::string comment;
    bool encrypted = false;
};
bool load_key(const std::string &file, Key *k, std::string *err);
std::string ed25519_new(const std::string &comment, const std::string &pass, std::string *pub_line);   // the private file's text

// ---------------------------------------------------------------- a connection
std::string ask(const std::string &prompt, bool echo, bool *ok = nullptr);   // from the terminal, whatever stdin is

struct Conn {
    Options o;
    int fd = -1;
    LIBSSH2_SESSION *s = nullptr;
    std::string ip, banner;
    uint64_t alive_at = 0;
    bool asked = false;                // the other side's questions reached whoever is signing in

    ~Conn() { close(); }
    bool open();                       // says itself what went wrong
    void close();
    bool pause(int ms = 1000);         // till the other side has something, or takes something. False: ^C, or the time is up
    std::string why();                 // libssh2's last error
    bool windows() const { return banner.find("Windows") != std::string::npos; }
    // Runs fn till it's done: libssh2 never blocks here, so ^C always works. ms 0: as long as it takes.
    int run(const std::function<int()> &fn, int ms = 0);
    LIBSSH2_CHANNEL *channel(const std::function<LIBSSH2_CHANNEL *()> &fn, int ms = 30000);
    // a command there, its output here; `in` goes to its stdin. Its exit status, -1 if it couldn't start.
    int exec(const std::string &cmd, const std::string &in, std::string *out);
private:
    bool dial();
    bool hello();
    bool check_host();
    bool sign_in();
    bool try_key(const Key &k);
};
bool stop();

}  // namespace ssh
