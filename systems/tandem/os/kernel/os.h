// tandem kernel API: processes, file descriptors, pipes, signals and the tty.
// Portable C++17 (no exceptions): the same code runs on the ESP32-S3 (FreeRTOS pthreads) and on a
// Linux PC (host test build). Every command runs as a process: its own thread, pid, fd table, cwd,
// environment and credentials.
#pragma once
#include <stdint.h>
#include <stdarg.h>
#include <stddef.h>
#include <errno.h>
#include <string>
#include <vector>
#include <memory>
#include <atomic>
#include <functional>
#include <mutex>

namespace os {

// Linux signal numbers (newlib's own numbering differs, so these are ours).
namespace sig {
enum : int { HUP = 1, INT = 2, QUIT = 3, ILL = 4, TRAP = 5, ABRT = 6, BUS = 7, FPE = 8, KILL = 9, USR1 = 10,
             SEGV = 11, USR2 = 12, PIPE = 13, ALRM = 14, TERM = 15, CHLD = 17, CONT = 18, STOP = 19, TSTP = 20,
             TTIN = 21, TTOU = 22, WINCH = 28, MAX = 31 };
const char *name(int s);     // "INT"
int number(const char *n);   // "INT", "SIGINT" or "2" -> 2, -1 if unknown
}

// ---------------------------------------------------------------- files
enum : int { RD = 1, WR = 2, RDWR = 3, APPEND = 4, CREAT = 8, TRUNC = 16, EXCL = 32, DIRECTORY = 64, NOFOLLOW = 128 };

struct File {
    int oflags = 0;
    std::string path;   // what it was opened as (for /proc/<pid>/fd and error messages)
    virtual ~File() {}
    // read: bytes, 0 at end of file, -errno on error. Blocking objects (pipes, the tty) wake on signals with -EINTR.
    virtual long read(void *, size_t) { return -EBADF; }
    virtual long write(const void *, size_t) { return -EBADF; }
    virtual long seek(long, int) { return -ESPIPE; }
    virtual bool isatty() const { return false; }
    virtual bool readable_now() { return true; }   // poll: would read() return without blocking?
    virtual int sync() { return 0; }
};
using FileP = std::shared_ptr<File>;

// An in-memory file: virtual files (/proc, /sys) and captured output. on_close sees what was written.
struct MemFile : File {
    std::string data;
    size_t pos = 0;
    std::function<int(const std::string &)> on_close;
    bool writable = false;
    ~MemFile() override;
    long read(void *b, size_t n) override;
    long write(const void *b, size_t n) override;
    long seek(long off, int whence) override;
};

// pipe(): {read end, write end}. The reader gets EOF once every copy of the write end is gone; a writer
// whose readers are all gone gets -EPIPE and SIGPIPE.
void make_pipe(FileP *rd, FileP *wr, size_t cap = 2048);

// ---------------------------------------------------------------- the tty (one console)
struct Termios {
    bool icanon = true, echo = true, isig = true, onlcr = true, icrnl = true, echoctl = true, ixon = false;
    uint8_t vintr = 3, vquit = 28, vsusp = 26, veof = 4, verase = 0x7f, vkill = 21, vwerase = 23;
};
// A terminal device: one per terminal window (/dev/pts/N), plus the system console. Every process has a
// controlling terminal (Proc::ctty) it got from its parent; the functions without a Tty act on that one.
struct TtyDev;
using TtyP = std::shared_ptr<TtyDev>;
struct TtyDev {
    std::string name;                 // "tty1", "pts/0"
    Termios tio;
    std::string line, ready;          // the canonical line being edited, bytes readable now
    int eofs = 0;                     // pending ^D marks (canonical)
    int fg = 1;                       // foreground process group
    int rows = 30, cols = 80;
    bool gone = false;                // hung up: reads give end of file
    std::atomic<bool> prompting{false};     // a shell waits at its prompt here,
    std::atomic<uint32_t> prompts{0};       // for the so manieth time,
    std::atomic<int> status{0};             // and what it ran last ended with this
    std::function<void(const char *, size_t)> out;   // where its bytes go (nullptr: the system console)
    std::recursive_mutex outmx;
    // what a window can do besides: show a program's picture (RGB565, row by row) over the text; nullptr takes it away
    std::function<void(const uint16_t *, int w, int h)> picture;
    struct Trouble { std::string file, type, text, help; int line = 0; } trouble;   // the error a Python script here ended with ("" type: none); both under outmx
};
TtyP console_tty();
TtyP tty_new(std::function<void(const char *, size_t)> out);   // a new /dev/pts/N
void tty_hangup(TtyP t);                               // the window closed: SIGHUP to its sessions
FileP tty_file(TtyP t);
TtyP ctty();                                           // the calling process's
int tty_picture(const uint16_t *px, int w, int h);     // on the caller's terminal; -ENOTTY if that can't
FileP tty();
void tty_input(const char *bytes, size_t n, TtyP t = nullptr);   // keyboard bytes arrive here
Termios tty_getattr();
void tty_setattr(const Termios &t);
void tty_winsize(int *rows, int *cols);
void tty_set_winsize(int rows, int cols, TtyP t = nullptr);      // sends SIGWINCH to the foreground group
int tty_fg();                                          // foreground process group
void tty_set_fg(int pgid);
std::string tty_name();                                // "/dev/pts/0"
std::string tty_name_of(int pid);                      // "pts/0", "?" for none
void tty_set_output(void (*fn)(const char *, size_t)); // where the console's bytes go

// ---------------------------------------------------------------- processes
enum class St : char { RUN = 'R', SLEEP = 'S', STOP = 'T', ZOMBIE = 'Z' };

struct Proc {
    int pid = 0, ppid = 0, pgid = 0, sid = 0;
    int uid = 0, gid = 0, euid = 0, egid = 0;
    std::vector<int> groups;
    std::string comm;      // short name (ps)
    std::string cmdline;   // full command line
    std::string cwd = "/";
    std::vector<std::string> env;   // exported environment, "NAME=value"
    int umask = 022;
    FileP fd[16];
    TtyP ctty;             // the controlling terminal
    bool gui = false;      // has a window on the desktop
    volatile uint32_t sigpend = 0;
    uint32_t sigignore = 0;    // ignored signals (nohup, trap '' INT)
    uint32_t sigcatch = 0;     // caught by the shell (trap): delivered as pending, not fatal
    volatile St state = St::RUN;
    int exit_status = 0;       // 0-255, or 128+signal when killed
    int stopsig = 0;           // signal that stopped it
    bool stop_reported = false;
    uint32_t start_ms = 0;
    size_t stack = 0;
    void *thread = nullptr;    // port thread handle
    uint64_t cpu_us = 0;       // filled in by the port when it can
    // Buffered stdout/stderr (flushed on newline when they are a tty, when full, and on exit).
    std::string obuf[3];
    std::string getenv(const char *name) const;
    void setenv(const std::string &name, const std::string &val);
    void unsetenv(const std::string &name);
};

Proc *self();                     // the process running on this thread
Proc *find(int pid);              // nullptr when it has gone (caller holds no lock; pointer valid until reaped)
std::vector<int> pids();          // every live pid, ascending
void proc_lock();                 // the process table lock, for walking pids() + find() consistently
void proc_unlock();

// Start a process: it inherits the caller's fds, cwd, env and credentials; fn runs on its own thread.
// Returns the pid or -errno. pgid 0 = its own pid starts a new group, -1 = the parent's group.
int spawn(const std::string &comm, const std::string &cmdline, size_t stack, int pgid, std::function<int()> fn,
          std::function<void(Proc *)> setup = nullptr);

void init_waits(bool on);        // false: pid 1 never waits (the desktop), so whatever is left to it is reaped at once
struct WaitResult { int pid = 0; bool exited = false, stopped = false; int status = 0; int sig = 0; };
// Wait for a child. pid -1 = any child; nohang returns pid 0 when none changed. Returns -ECHILD when none left.
int wait(int pid, WaitResult *r, bool nohang = false, bool untraced = true);

int kill(int pid, int signo);          // pid < 0: the whole group -pid
int signal_group(int pgid, int signo);
bool fatal_pending();                  // the current process should stop (INT/TERM/KILL/HUP/PIPE/QUIT)
bool check();                          // handles stop/continue; returns fatal_pending()
int take_signal();                     // for the shell's trap handling: next caught signal or 0
void sleep_ms(uint32_t ms);            // interruptible; returns early on a fatal signal
uint32_t millis();
uint64_t micros();
void notify_all();                     // wake every waiter (state changes)
void wait_change(uint32_t ms);         // block until notify_all or timeout

// ---------------------------------------------------------------- fd helpers for commands
long read(int fd, void *buf, size_t n);
long write(int fd, const void *buf, size_t n);
int close(int fd);
int dup2(int from, int to);
FileP get(int fd);
void set(int fd, FileP f);
bool isatty(int fd);
void flush(int fd = -1);               // -1 = 1 and 2
int out(const char *s);                // stdout, buffered
int out(const std::string &s);
int outn(const char *s, size_t n);
int outc(char c);
int printf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
int eprintf(const char *fmt, ...) __attribute__((format(printf, 1, 2)));   // stderr
std::string format(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
std::string vformat(const char *fmt, va_list ap);

// Line reader over an fd (or any File), keeps its own buffer.
struct Reader {
    FileP f;
    char buf[512];
    int pos = 0, len = 0;
    bool eof = false;
    explicit Reader(int fd);
    explicit Reader(FileP file) : f(file) {}
    int getc();                         // -1 at EOF
    bool getline(std::string &line);    // without the newline; false at EOF with nothing read
    bool getline_nl(std::string &line, bool *had_nl);
    long read(void *b, size_t n);
};
std::string read_all(int fd, size_t limit = 256 * 1024);

// ---------------------------------------------------------------- commands
struct Cmd {
    const char *name;
    int (*fn)(int argc, char **argv);
    uint16_t stack_kb;
    const char *summary;
    Cmd *next;
};
struct CmdReg { CmdReg(Cmd *c); };
const Cmd *find_cmd(const char *name);
const Cmd *first_cmd();

#define DCMD(nm, stk, summ)                                                       \
    static int cmd_##nm(int argc, char **argv);                                  \
    static ::os::Cmd s_cmd_##nm = {#nm, cmd_##nm, stk, summ, nullptr};           \
    static ::os::CmdReg s_reg_##nm(&s_cmd_##nm);                                 \
    static int cmd_##nm(int argc, char **argv)
// For names that are not C identifiers ("[", "sha256sum" is fine): alias an existing function.
#define DCMD_ALIAS(id, nmstr, fnc, stk, summ)                                     \
    static ::os::Cmd s_cmd_##id = {nmstr, fnc, stk, summ, nullptr};              \
    static ::os::CmdReg s_reg_##id(&s_cmd_##id);

// getopt-style option parser. spec: "al:n" (':' after a letter takes a value). Long options map to
// short ones with longs = "all=a,lines:n,help=h" (':' takes a value). Stops at "--" or the first
// non-option (unless permute). Unknown options return '?' after printing "cmd: invalid option".
struct Getopt {
    int argc;
    char **argv;
    const char *spec, *longs;
    int ind = 1;
    const char *arg = nullptr;
    int opt = 0;
    bool quiet = false;
    std::string longname;
    Getopt(int c, char **v, const char *s, const char *l = nullptr) : argc(c), argv(v), spec(s), longs(l) {}
    int next();
    int sub = 0;
};

int usage(const char *cmd, const char *text);   // prints "Usage: ..." to stderr, returns 2
int errmsg(const char *cmd, const char *fmt, ...) __attribute__((format(printf, 2, 3)));   // "cmd: ...", returns 1
std::string human(uint64_t bytes);             // 1.2K 3.4M
const char *errstr(int e);                     // strerror for a positive or negative errno

// ---------------------------------------------------------------- boot
void kernel_init();                            // process table + pid 1 for the calling thread
void dmesg_log(const char *line);              // kernel ring buffer (dmesg)
std::string dmesg_text();
extern const char *const KERNEL_RELEASE;       // "1.0.0-tandem"
extern const char *const KERNEL_VERSION;

}  // namespace os
