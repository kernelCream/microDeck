// Between MicroPython (C, modtandem.c) and Tandem (C++, python.cpp). No exception of either side crosses it: these
// return a count or 0, or -errno. -EINTR: a signal came; the caller lets Python deal with it (Ctrl C) and asks again.
#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

enum { PY_NONE = -9999 };                // there is none

// ---- the interpreter this thread runs
struct py_job { char how; const char *src; int argc; char **argv; const char *dir; };   // how: r a prompt, f a file, c a string, m a module, i what comes in
int py_main(const struct py_job *j, void *stack_top, size_t stack);
void *py_heap(size_t n);                 // NULL: enough is enough
void py_heap_free(void *p);
size_t py_heap_room(void);
int py_signal(void);                     // 0, 2 Ctrl C, -1 it has to end now
void py_raw(int on);                     // the terminal: keys one by one, or as programs have it
uint32_t py_ms(void);
uint64_t py_us(void);
int py_sleep(uint32_t ms);               // -EINTR when woken
void py_random(void *b, size_t n);
void py_keys(int on);                    // keys as they're pressed and not shown, Ctrl C still a signal; until input() or the end
int py_key(char *b, size_t n, int ms);   // one key (n >= 8): its bytes; 0 none came in ms (-1: waits), -EPIPE no more will
int py_picture(const uint16_t *px, int w, int h);   // over the terminal; NULL: the text again
void py_trouble(const char *file, int line, const char *type, const char *text);   // what a script ended with
const char *py_explain(const char *type, const char *text);   // an error in plain words, NULL: nothing to add
int py_line(char **s, size_t *n);        // a line of stdin without its end; 1 end of file. The caller frees s

// ---- files
typedef struct pyf pyf;
enum { PYF_R = 1, PYF_W = 2, PYF_A = 4, PYF_NEW = 8, PYF_CLEAR = 16, PYF_X = 32 };
int pyf_open(const char *path, int flags, pyf **out);
int pyf_pipe(pyf **rd, pyf **wr);
long pyf_read(pyf *f, int fd, void *b, size_t n);        // f NULL: the process's own fd 0, 1, 2
long pyf_write(pyf *f, int fd, const void *b, size_t n);
long pyf_seek(pyf *f, long off, int whence);
int pyf_flush(pyf *f, int fd);
int pyf_close(pyf *f);                                   // and frees it
int pyf_ready(pyf *f, int fd);
int pyf_isatty(pyf *f, int fd);

struct py_stat { uint32_t mode, uid, gid, nlink; uint64_t size, ino; int64_t mtime; };
int py_stat(const char *path, struct py_stat *st, int follow);
int py_list(const char *dir, void (*each)(void *, const char *, size_t), void *arg);
int py_path(char op, const char *a, const char *b, long n);   // m mkdir  d rmdir  u unlink  r rename  c chdir  p chmod  t truncate  s symlink  w utime  a access
int py_text(char op, const char *a, char *out, size_t n);     // c getcwd  r realpath  l readlink  e getenv  a abspath; the length
int py_env(char op, const char *name, const char *val);       // s set  u unset
void py_environ(void (*each)(void *, const char *, size_t), void *arg);
int py_ids(int what);                                          // 0 pid 1 ppid 2 uid 3 gid 4 euid 5 columns 6 rows

// ---- programs
struct py_run { const char *cmd; const char *in; size_t in_n; int out, err; int timeout_ms; char *o, *e; size_t o_n, e_n; int status; };   // out, err: 0 as ours, 1 kept, 2 nowhere, 3 err with out
int py_run(struct py_run *r);
int py_spawn(const char *cmd, pyf *in, pyf *out, pyf *err, int err_too);   // a pid
int py_wait(int pid, int nohang, int *status);                              // 1 ended, 0 not yet
int py_kill(int pid, int sig);

// ---- the network
typedef struct pys pys;
int pys_new(int type, pys **out);        // 1 stream, 2 datagrams
void pys_timeout(pys *s, int ms);        // -1 for ever, 0 never waits
int pys_connect(pys *s, const char *host, int port);
int pys_bind(pys *s, const char *host, int port);
int pys_listen(pys *s, int n);
int pys_accept(pys *s, pys **out, char ip[16], int *port);
long pys_send(pys *s, const void *b, size_t n);
long pys_recv(pys *s, void *b, size_t n);
long pys_sendto(pys *s, const void *b, size_t n, const char *host, int port);
long pys_recvfrom(pys *s, void *b, size_t n, char ip[16], int *port);
int pys_opt(pys *s, int what, int v);    // 1 reuse the address, 2 broadcast, 3 no delay, 4 keep alive
int pys_name(pys *s, int peer, char ip[16], int *port);
int pys_shutdown(pys *s, int how);
int pys_fd(pys *s);
int pys_ready(pys *s, int rd, int wr);   // 1 reading, 2 writing, 4 closed or broken
int pys_tls(pys *s, const char *host, int verify, char *why, size_t why_n);
int pys_tls_info(pys *s, char *b, size_t n);
void pys_close(pys *s);                  // and frees it
int py_resolve(const char *host, char ip[16]);
int py_ping(const char *host, int timeout_ms, int seq, uint32_t *us, int *ttl, char ip[16]);
int py_wifi(char *b, size_t n);          // lines of name, dBm, channel, security, tab between

// ---- digests
typedef struct pyh pyh;
pyh *pyh_new(const char *name, int *size);
void pyh_update(pyh *h, const void *b, size_t n);
int pyh_digest(const pyh *h, uint8_t out[64]);   // it can go on afterwards
void pyh_free(pyh *h);

// ---- regular expressions (pyre.cpp); a match is pairs of byte offsets, -1 for a group that took no part, then the group that ended last
typedef struct pyx pyx;
pyx *pyx_new(const char *pat, size_t n, int flags, char *err, size_t en);
void pyx_free(pyx *r);
int pyx_groups(const pyx *r);
int pyx_flags(const pyx *r);
int pyx_name(const pyx *r, int i, const char **name);                                      // the i-th named group's number, -1 past the last
int pyx_exec(const pyx *r, const char *s, size_t n, size_t at, int mode, long *caps);

// ---- the deck
void py_beep(int hz, int ms, int vol);
int py_deck(int what);                   // 0 battery %, 1 battery mV, 2 the chip's temperature x 100, 3 free memory
int py_tilt(float g[6]);                 // acceleration in g, turning in degrees a second
int py_i2c(uint8_t *at, int n);
#ifdef __cplusplus
}
#endif
