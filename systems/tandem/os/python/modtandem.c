// MicroPython's side of Tandem: how an interpreter begins and ends, files, sockets, digests, and the module _tandem that
// lib/*.py build os, time, socket, subprocess and the rest from. Every running python has a state of its own (py_state).
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "py/builtin.h"
#include "py/compile.h"
#include "py/cstack.h"
#include "py/gc.h"
#include "py/lexer.h"
#include "py/mperrno.h"
#include "py/mphal.h"
#include "py/objexcept.h"
#include "py/objlist.h"
#include "py/objmodule.h"
#include "py/objstr.h"
#include "py/objtuple.h"
#include "py/repl.h"
#include "shared/readline/readline.h"
#include "py/runtime.h"
#include "py/smallint.h"
#include "py/stream.h"
#include "shared/runtime/pyexec.h"
#include "bridge.h"

__thread mp_state_ctx_t *py_state;

const char py_help_text[] =
    "This is MicroPython: Python 3's language, with a smaller library.\n"
    "\n"
    "Ctrl C stops what's running, Ctrl D or exit() leaves. Tab completes a name, up and down go back to earlier lines.\n"
    "\n"
    "help(\"modules\")   what can be imported\n"
    "import deck        the speaker, battery, motion sensor and radio of this deck\n"
    "from snakebyte import *   SnakeByte's toolbox; scr draws on the screen\n"
    "python file.py     runs a script, from the shell\n";

// ---------------------------------------------------------------- errors, by the names CPython gives them
#define ERROR_TYPE(name, base) \
    MP_DEFINE_CONST_OBJ_TYPE(py_type_##name, MP_QSTR_##name, MP_TYPE_FLAG_NONE, make_new, mp_obj_exception_make_new, print, mp_obj_exception_print, attr, mp_obj_exception_attr, parent, &base);
ERROR_TYPE(FileNotFoundError, mp_type_OSError)
ERROR_TYPE(FileExistsError, mp_type_OSError)
ERROR_TYPE(PermissionError, mp_type_OSError)
ERROR_TYPE(IsADirectoryError, mp_type_OSError)
ERROR_TYPE(NotADirectoryError, mp_type_OSError)
ERROR_TYPE(TimeoutError, mp_type_OSError)
ERROR_TYPE(ConnectionError, mp_type_OSError)
ERROR_TYPE(ConnectionRefusedError, py_type_ConnectionError)
ERROR_TYPE(ConnectionResetError, py_type_ConnectionError)
ERROR_TYPE(BrokenPipeError, py_type_ConnectionError)
ERROR_TYPE(BlockingIOError, mp_type_OSError)
ERROR_TYPE(ChildProcessError, mp_type_OSError)
ERROR_TYPE(InterruptedError, mp_type_OSError)
ERROR_TYPE(ProcessLookupError, mp_type_OSError)
ERROR_TYPE(ModuleNotFoundError, mp_type_ImportError)
ERROR_TYPE(RecursionError, mp_type_RuntimeError)
ERROR_TYPE(UnboundLocalError, mp_type_NameError)
ERROR_TYPE(UnicodeDecodeError, mp_type_UnicodeError)
ERROR_TYPE(UnicodeEncodeError, mp_type_UnicodeError)
ERROR_TYPE(Warning, mp_type_Exception)
ERROR_TYPE(UserWarning, py_type_Warning)
ERROR_TYPE(DeprecationWarning, py_type_Warning)
ERROR_TYPE(RuntimeWarning, py_type_Warning)
ERROR_TYPE(FutureWarning, py_type_Warning)

MP_NORETURN void py_raise_os(int e, const char *what)
{
    if (e < 0) e = -e;
    const mp_obj_type_t *t = &mp_type_OSError;
    switch (e) {
        case ENOENT: t = &py_type_FileNotFoundError; break;
        case EEXIST: t = &py_type_FileExistsError; break;
        case EACCES: case EPERM: t = &py_type_PermissionError; break;
        case EISDIR: t = &py_type_IsADirectoryError; break;
        case ENOTDIR: t = &py_type_NotADirectoryError; break;
        case ETIMEDOUT: t = &py_type_TimeoutError; break;
        case ECONNREFUSED: t = &py_type_ConnectionRefusedError; break;
        case ECONNRESET: case ECONNABORTED: t = &py_type_ConnectionResetError; break;
        case EPIPE: t = &py_type_BrokenPipeError; break;
        case EAGAIN: case EINPROGRESS: t = &py_type_BlockingIOError; break;
        case ECHILD: t = &py_type_ChildProcessError; break;
        case ESRCH: t = &py_type_ProcessLookupError; break;
        default: break;
    }
    const char *text = strerror(e);
    vstr_t v;
    vstr_init(&v, 48);
    vstr_add_str(&v, text);
    if (what) vstr_printf(&v, ": '%s'", what);
    mp_obj_t a[2] = {MP_OBJ_NEW_SMALL_INT(e), mp_obj_new_str_from_vstr(&v)};
    nlr_raise(mp_obj_exception_make_new(t, 2, 0, a));
}
static void check(int e) { if (e < 0) py_raise_os(e, NULL); }
static void check_for(int e, mp_obj_t name) { if (e < 0) py_raise_os(e, mp_obj_str_get_str(name)); }

// ---------------------------------------------------------------- signals: Ctrl C is an exception, the rest is the end
void py_look(void)
{
    const int s = py_signal();
    if (s == 2) mp_sched_keyboard_interrupt();
    else if (s) mp_sched_vm_abort();
}
static void pending(void)   // something was cut short: Python hears why
{
    py_look();
    mp_handle_pending(MP_HANDLE_PENDING_CALLBACKS_AND_EXCEPTIONS);
}
static void wait_ms(uint32_t ms)
{
    const uint32_t t0 = py_ms();
    for (;;) {
        const uint32_t gone = py_ms() - t0;
        if (gone >= ms) { mp_handle_pending(MP_HANDLE_PENDING_CALLBACKS_AND_EXCEPTIONS); return; }
        if (py_sleep(ms - gone)) pending();
    }
}
void mp_hal_delay_ms(mp_uint_t ms) { wait_ms((uint32_t)ms); }
void mp_hal_delay_us(mp_uint_t us)
{
    const uint64_t end = py_us() + us;
    if (us >= 3000) wait_ms((uint32_t)(us / 1000 - 1));
    while (py_us() < end) {}
}
void py_wfe(int ms) { if (py_sleep(ms < 0 || ms > 20 ? 20 : ms ? (uint32_t)ms : 1)) py_look(); }
uint32_t py_seed(void) { uint32_t v; py_random(&v, sizeof v); return v; }

// ---------------------------------------------------------------- memory
size_t gc_get_max_new_split(void) { return py_heap_room(); }
#if defined(__XTENSA__)
// The registers are in windows: calls deep enough write all of them to the stack.
static __attribute__((noinline)) void collect_from(volatile int depth)
{
    if (depth) collect_from(depth - 1);
    else {
        void *volatile here = NULL;
        void **sp = (void **)((uintptr_t)&here & ~(uintptr_t)(sizeof(void *) - 1));
        gc_collect_root(sp, ((uintptr_t)MP_STATE_THREAD(stack_top) - (uintptr_t)sp) / sizeof(void *));
    }
}
#else
#include <setjmp.h>
static __attribute__((noinline)) void collect_from(volatile int depth)
{
    jmp_buf regs;
    __builtin_unwind_init();
    setjmp(regs);
    void **sp = (void **)((uintptr_t)&regs & ~(uintptr_t)(sizeof(void *) - 1));
    if ((void *)&depth < (void *)sp) sp = (void **)((uintptr_t)&depth & ~(uintptr_t)(sizeof(void *) - 1));
    gc_collect_root(sp, ((uintptr_t)MP_STATE_THREAD(stack_top) - (uintptr_t)sp) / sizeof(void *));
}
#endif
void gc_collect(void)
{
    gc_collect_start();
    collect_from(9);
    gc_collect_end();
}
void nlr_jump_fail(void *val) { (void)val; abort(); }
#ifndef NDEBUG
void MP_WEAK __assert_func(const char *file, int line, const char *func, const char *expr) { (void)file, (void)line, (void)func, (void)expr; abort(); }
#endif

// ---------------------------------------------------------------- the terminal
static void tx(int fd, const char *s, size_t n)
{
    while (n) {
        const long k = pyf_write(NULL, fd, s, n);
        if (k == -EINTR) { py_look(); return; }
        if (k <= 0) return;
        s += k, n -= (size_t)k;
    }
}
mp_uint_t mp_hal_stdout_tx_strn(const char *s, size_t n) { tx(1, s, n); return n; }
void mp_hal_stdout_tx_strn_cooked(const char *s, size_t n) { tx(1, s, n); }
void mp_hal_stdout_tx_str(const char *s) { tx(1, s, strlen(s)); }
static void err_strn(void *d, const char *s, size_t n) { (void)d; tx(2, s, n); }
const mp_print_t py_stderr_print = {NULL, err_strn};
void mp_hal_set_interrupt_char(int c) { (void)c; }
void mp_hal_stdio_mode_raw(void) { py_raw(1); }
void mp_hal_stdio_mode_orig(void) { py_raw(0); }
int mp_hal_stdin_rx_chr(void)
{
    pyf_flush(NULL, 1);
    for (;;) {
        unsigned char c;
        const long k = pyf_read(NULL, 0, &c, 1);
        if (k == 1) return c;
        if (k == -EINTR && py_signal() >= 0) continue;
        mp_raise_type_arg(&mp_type_SystemExit, MP_OBJ_NEW_SMALL_INT(0));   // the window was closed
    }
}
int mp_hal_readline(vstr_t *v, const char *prompt)   // input()
{
    py_keys(0);
    tx(1, prompt, strlen(prompt));
    pyf_flush(NULL, 1);
    for (;;) {
        char *s;
        size_t n;
        const int e = py_line(&s, &n);
        if (e == -EINTR) { pending(); continue; }
        if (e) return 4;
        vstr_add_strn(v, s, n);
        free(s);
        return '\r';
    }
}

// ---------------------------------------------------------------- files
typedef struct { mp_obj_base_t base; pyf *f; int fd; bool open, rd, wr; qstr name; } file_t;   // f NULL: standard input, output or errors
static const mp_obj_type_t text_type, bytes_type;
static file_t *file_of(mp_obj_t o) { file_t *f = MP_OBJ_TO_PTR(o); if (!f->open) mp_raise_ValueError(MP_ERROR_TEXT("I/O operation on closed file")); return f; }
static mp_obj_t new_file(pyf *f, bool text, bool rd, bool wr, qstr name)
{
    file_t *o = mp_obj_malloc_with_finaliser(file_t, text ? &text_type : &bytes_type);
    o->f = f, o->fd = -1, o->open = true, o->rd = rd, o->wr = wr, o->name = name;
    return MP_OBJ_FROM_PTR(o);
}
static mp_uint_t file_read(mp_obj_t self, void *b, mp_uint_t n, int *err)
{
    file_t *f = file_of(self);
    if (!f->rd) { *err = EBADF; return MP_STREAM_ERROR; }
    if (!f->f) pyf_flush(NULL, 1);
    for (;;) {
        const long k = pyf_read(f->f, f->fd, b, n);
        if (k == -EINTR) { pending(); continue; }
        if (k < 0) { *err = (int)-k; return MP_STREAM_ERROR; }
        return (mp_uint_t)k;
    }
}
static mp_uint_t file_write(mp_obj_t self, const void *b, mp_uint_t n, int *err)
{
    file_t *f = file_of(self);
    if (!f->wr) { *err = EBADF; return MP_STREAM_ERROR; }
    for (;;) {
        const long k = pyf_write(f->f, f->fd, b, n);
        if (k == -EINTR) { pending(); continue; }
        if (k < 0) { *err = (int)-k; return MP_STREAM_ERROR; }
        return (mp_uint_t)k;
    }
}
static mp_uint_t file_ioctl(mp_obj_t self, mp_uint_t req, uintptr_t arg, int *err)
{
    file_t *f = MP_OBJ_TO_PTR(self);
    if (req == MP_STREAM_CLOSE) {
        if (!f->open || !f->f) return 0;
        f->open = false;
        const int e = pyf_close(f->f);
        f->f = NULL;
        if (e < 0) { *err = -e; return MP_STREAM_ERROR; }
        return 0;
    }
    file_of(self);
    switch (req) {
        case MP_STREAM_FLUSH: { const int e = f->wr ? pyf_flush(f->f, f->fd) : 0; if (e < 0 && e != -EINTR) { *err = -e; return MP_STREAM_ERROR; } return 0; }
        case MP_STREAM_SEEK: {
            struct mp_stream_seek_t *s = (struct mp_stream_seek_t *)arg;
            const long at = f->f ? pyf_seek(f->f, (long)s->offset, s->whence) : -ESPIPE;
            if (at < 0) { *err = (int)-at; return MP_STREAM_ERROR; }
            s->offset = at;
            return 0;
        }
        case MP_STREAM_POLL: return (arg & MP_STREAM_POLL_RD && f->rd && pyf_ready(f->f, f->fd) ? MP_STREAM_POLL_RD : 0) | (f->wr ? arg & MP_STREAM_POLL_WR : 0);
        case MP_STREAM_GET_FILENO: if (f->fd >= 0) return (mp_uint_t)f->fd; break;
        default: break;
    }
    *err = EINVAL;
    return MP_STREAM_ERROR;
}
static mp_obj_t file_puts(mp_obj_t self, mp_obj_t data)
{
    const bool text = file_of(self)->base.type == &text_type;
    if (text != mp_obj_is_str(data)) mp_raise_msg_varg(&mp_type_TypeError, text ? MP_ERROR_TEXT("write() argument must be str, not %s") : MP_ERROR_TEXT("a bytes-like object is required, not '%s'"), mp_obj_get_type_str(data));
    mp_buffer_info_t b;
    mp_get_buffer_raise(data, &b, MP_BUFFER_READ);
    int err = 0;
    mp_stream_rw(self, b.buf, b.len, &err, MP_STREAM_RW_WRITE);
    if (err) py_raise_os(err, NULL);
    return mp_obj_new_int_from_uint(text ? utf8_charlen(b.buf, b.len) : b.len);
}
static MP_DEFINE_CONST_FUN_OBJ_2(file_puts_obj, file_puts);
static mp_obj_t file_exit(size_t n, const mp_obj_t *a) { (void)n; return mp_stream_close(a[0]); }
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(file_exit_obj, 4, 4, file_exit);
static mp_obj_t file_isatty(mp_obj_t self) { file_t *f = file_of(self); return mp_obj_new_bool(pyf_isatty(f->f, f->fd)); }
static MP_DEFINE_CONST_FUN_OBJ_1(file_isatty_obj, file_isatty);
static mp_obj_t file_writelines(mp_obj_t self, mp_obj_t lines)
{
    mp_obj_iter_buf_t ib;
    mp_obj_t it = mp_getiter(lines, &ib), s;
    while ((s = mp_iternext(it)) != MP_OBJ_STOP_ITERATION) { size_t n; const char *b = mp_obj_str_get_data(s, &n); mp_stream_write(self, b, n, MP_STREAM_RW_WRITE); }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(file_writelines_obj, file_writelines);
static mp_obj_t file_readable(mp_obj_t self) { return mp_obj_new_bool(file_of(self)->rd); }
static MP_DEFINE_CONST_FUN_OBJ_1(file_readable_obj, file_readable);
static mp_obj_t file_writable(mp_obj_t self) { return mp_obj_new_bool(file_of(self)->wr); }
static MP_DEFINE_CONST_FUN_OBJ_1(file_writable_obj, file_writable);
static const mp_rom_map_elem_t file_table[] = {
    {MP_ROM_QSTR(MP_QSTR_read), MP_ROM_PTR(&mp_stream_read_obj)},
    {MP_ROM_QSTR(MP_QSTR_readinto), MP_ROM_PTR(&mp_stream_readinto_obj)},
    {MP_ROM_QSTR(MP_QSTR_readline), MP_ROM_PTR(&mp_stream_unbuffered_readline_obj)},
    {MP_ROM_QSTR(MP_QSTR_readlines), MP_ROM_PTR(&mp_stream_unbuffered_readlines_obj)},
    {MP_ROM_QSTR(MP_QSTR_write), MP_ROM_PTR(&file_puts_obj)},
    {MP_ROM_QSTR(MP_QSTR_writelines), MP_ROM_PTR(&file_writelines_obj)},
    {MP_ROM_QSTR(MP_QSTR_seek), MP_ROM_PTR(&mp_stream_seek_obj)},
    {MP_ROM_QSTR(MP_QSTR_tell), MP_ROM_PTR(&mp_stream_tell_obj)},
    {MP_ROM_QSTR(MP_QSTR_flush), MP_ROM_PTR(&mp_stream_flush_obj)},
    {MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&mp_stream_close_obj)},
    {MP_ROM_QSTR(MP_QSTR_isatty), MP_ROM_PTR(&file_isatty_obj)},
    {MP_ROM_QSTR(MP_QSTR_readable), MP_ROM_PTR(&file_readable_obj)},
    {MP_ROM_QSTR(MP_QSTR_writable), MP_ROM_PTR(&file_writable_obj)},
    {MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&mp_stream_close_obj)},
    {MP_ROM_QSTR(MP_QSTR___enter__), MP_ROM_PTR(&mp_identity_obj)},
    {MP_ROM_QSTR(MP_QSTR___exit__), MP_ROM_PTR(&file_exit_obj)},
};
static MP_DEFINE_CONST_DICT(file_dict, file_table);
static void file_attr(mp_obj_t self, qstr a, mp_obj_t *dest)
{
    file_t *f = MP_OBJ_TO_PTR(self);
    if (dest[0] != MP_OBJ_NULL) return;
    if (a == MP_QSTR_closed) dest[0] = mp_obj_new_bool(!f->open);
    else if (a == MP_QSTR_name) dest[0] = f->fd >= 0 ? MP_OBJ_NEW_SMALL_INT(f->fd) : MP_OBJ_NEW_QSTR(f->name);
    else if (a == MP_QSTR_encoding && f->base.type == &text_type) dest[0] = MP_OBJ_NEW_QSTR(MP_QSTR_utf_hyphen_8);
    else if (a == MP_QSTR_buffer && f->fd >= 0) {
        file_t *o = mp_obj_malloc(file_t, &bytes_type);
        o->f = NULL, o->fd = f->fd, o->open = true, o->rd = f->rd, o->wr = f->wr, o->name = f->name;
        dest[0] = MP_OBJ_FROM_PTR(o);
    } else dest[1] = MP_OBJ_SENTINEL;   // its methods
}
static void file_print(const mp_print_t *p, mp_obj_t self, mp_print_kind_t k)
{
    (void)k;
    file_t *f = MP_OBJ_TO_PTR(self);
    if (f->fd >= 0) mp_printf(p, "<file %d>", f->fd); else mp_printf(p, "<file '%q'>", f->name);
}
static const mp_stream_p_t text_p = {.read = file_read, .write = file_write, .ioctl = file_ioctl, .is_text = true};
static const mp_stream_p_t bytes_p = {.read = file_read, .write = file_write, .ioctl = file_ioctl};
static MP_DEFINE_CONST_OBJ_TYPE(text_type, MP_QSTR_TextIOWrapper, MP_TYPE_FLAG_ITER_IS_STREAM, print, file_print, attr, file_attr, protocol, &text_p, locals_dict, &file_dict);
static MP_DEFINE_CONST_OBJ_TYPE(bytes_type, MP_QSTR_FileIO, MP_TYPE_FLAG_ITER_IS_STREAM, print, file_print, attr, file_attr, protocol, &bytes_p, locals_dict, &file_dict);
const file_t mp_sys_stdin_obj = {{&text_type}, NULL, 0, true, true, false, MP_QSTR_stdin};
const file_t mp_sys_stdout_obj = {{&text_type}, NULL, 1, true, false, true, MP_QSTR_stdout};
const file_t mp_sys_stderr_obj = {{&text_type}, NULL, 2, true, false, true, MP_QSTR_stderr};

static mp_obj_t py_open(size_t n, const mp_obj_t *pos, mp_map_t *kw)
{
    enum { A_file, A_mode };
    static const mp_arg_t allowed[] = {
        {MP_QSTR_file, MP_ARG_OBJ | MP_ARG_REQUIRED, {.u_rom_obj = MP_ROM_NONE}},
        {MP_QSTR_mode, MP_ARG_OBJ, {.u_rom_obj = MP_ROM_QSTR(MP_QSTR_r)}},
        {MP_QSTR_buffering, MP_ARG_INT, {.u_int = -1}},
        {MP_QSTR_encoding, MP_ARG_OBJ, {.u_rom_obj = MP_ROM_NONE}},
        {MP_QSTR_errors, MP_ARG_OBJ, {.u_rom_obj = MP_ROM_NONE}},
        {MP_QSTR_newline, MP_ARG_OBJ, {.u_rom_obj = MP_ROM_NONE}},
    };
    mp_arg_val_t a[MP_ARRAY_SIZE(allowed)];
    mp_arg_parse_all(n, pos, kw, MP_ARRAY_SIZE(allowed), allowed, a);
    mp_obj_t name = a[A_file].u_obj;
    if (!mp_obj_is_str(name)) name = mp_obj_str_make_new(&mp_type_str, 1, 0, &name);   // a Path
    int fl = 0;
    bool text = true;
    for (const char *m = mp_obj_str_get_str(a[A_mode].u_obj); *m; m++) switch (*m) {
        case 'r': fl |= PYF_R; break;
        case 'w': fl |= PYF_W | PYF_NEW | PYF_CLEAR; break;
        case 'a': fl |= PYF_W | PYF_NEW | PYF_A; break;
        case 'x': fl |= PYF_W | PYF_NEW | PYF_X; break;
        case '+': fl |= PYF_R | PYF_W; break;
        case 'b': text = false; break;
        case 't': break;
        default: mp_raise_ValueError(MP_ERROR_TEXT("invalid mode"));
    }
    pyf *f;
    check_for(pyf_open(mp_obj_str_get_str(name), fl, &f), name);
    return new_file(f, text, fl & PYF_R, fl & PYF_W, mp_obj_str_get_qstr(name));
}
MP_DEFINE_CONST_FUN_OBJ_KW(mp_builtin_open_obj, 1, py_open);

// ---------------------------------------------------------------- importing, and reading a script
mp_import_stat_t mp_import_stat(const char *path)
{
    struct py_stat s;
    if (py_stat(path, &s, 1)) return MP_IMPORT_STAT_NO_EXIST;
    return (s.mode & 0170000) == 0040000 ? MP_IMPORT_STAT_DIR : MP_IMPORT_STAT_FILE;
}
typedef struct { pyf *f; int fd; uint16_t at, n; unsigned char b[1024]; } reader_t;
static mp_uint_t reader_byte(void *d)
{
    reader_t *r = d;
    if (r->at == r->n) {
        const long k = pyf_read(r->f, r->fd, r->b, sizeof r->b);
        if (k <= 0) return MP_READER_EOF;
        r->at = 0, r->n = (uint16_t)k;
    }
    return r->b[r->at++];
}
static void reader_close(void *d) { reader_t *r = d; if (r->f) pyf_close(r->f); m_del_obj(reader_t, r); }
static mp_lexer_t *lexer_of(pyf *f, int fd, qstr name)
{
    reader_t *r = m_new_obj(reader_t);
    r->f = f, r->fd = fd, r->at = r->n = 0;
    mp_reader_t rd = {r, reader_byte, reader_close};
    if (reader_byte(r) != 0xEF) { if (r->n) r->at = 0; }   // Windows' mark at the start of a text
    else if (r->n > 2) r->at = 3;
    return mp_lexer_new(name, rd);
}
mp_lexer_t *mp_lexer_new_from_file(qstr name)
{
    pyf *f;
    const int e = pyf_open(qstr_str(name), PYF_R, &f);
    if (e) py_raise_os(e, qstr_str(name));
    return lexer_of(f, -1, name);
}

// ---------------------------------------------------------------- sockets
typedef struct { mp_obj_base_t base; pys *s; int type; } sock_t;
static const mp_obj_type_t sock_type;
static pys *sock_of(mp_obj_t o) { sock_t *s = MP_OBJ_TO_PTR(o); if (!s->s) py_raise_os(EBADF, NULL); return s->s; }
static mp_obj_t new_sock(pys *s, int type) { sock_t *o = mp_obj_malloc_with_finaliser(sock_t, &sock_type); o->s = s, o->type = type; return MP_OBJ_FROM_PTR(o); }
static mp_obj_t sock_make(const mp_obj_type_t *t, size_t n, size_t kw, const mp_obj_t *a)
{
    (void)t;
    mp_arg_check_num(n, kw, 0, 4, false);
    const int type = n > 1 ? mp_obj_get_int(a[1]) : 1;
    pys *s;
    check(pys_new(type, &s));
    return new_sock(s, type);
}
static void address(mp_obj_t o, const char **host, int *port)
{
    mp_obj_t *v;
    size_t n;
    mp_obj_get_array(o, &n, &v);
    if (n < 2) mp_raise_ValueError(MP_ERROR_TEXT("an address is (host, port)"));
    *host = mp_obj_str_get_str(v[0]), *port = mp_obj_get_int(v[1]);
    if (*port < 0 || *port > 65535) mp_raise_msg(&mp_type_OverflowError, MP_ERROR_TEXT("port must be 0-65535."));
}
static mp_obj_t pair(mp_obj_t a, mp_obj_t b) { mp_obj_t v[2] = {a, b}; return mp_obj_new_tuple(2, v); }
static mp_obj_t addr_obj(const char *ip, int port) { return pair(mp_obj_new_str(ip, strlen(ip)), MP_OBJ_NEW_SMALL_INT(port)); }
#define AGAIN(e, what) do { e = (what); if (e == -EINTR) pending(); } while (e == -EINTR)
static mp_obj_t sock_connect(mp_obj_t self, mp_obj_t to)
{
    const char *h; int p, e;
    address(to, &h, &p);
    AGAIN(e, pys_connect(sock_of(self), h, p));
    check(e);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(sock_connect_obj, sock_connect);
static mp_obj_t sock_connect_ex(mp_obj_t self, mp_obj_t to)
{
    const char *h; int p, e;
    address(to, &h, &p);
    AGAIN(e, pys_connect(sock_of(self), h, p));
    return MP_OBJ_NEW_SMALL_INT(-e);
}
static MP_DEFINE_CONST_FUN_OBJ_2(sock_connect_ex_obj, sock_connect_ex);
static mp_obj_t sock_bind(mp_obj_t self, mp_obj_t to) { const char *h; int p; address(to, &h, &p); check(pys_bind(sock_of(self), h, p)); return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_2(sock_bind_obj, sock_bind);
static mp_obj_t sock_listen(size_t n, const mp_obj_t *a) { check(pys_listen(sock_of(a[0]), n > 1 ? mp_obj_get_int(a[1]) : 5)); return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(sock_listen_obj, 1, 2, sock_listen);
static mp_obj_t sock_accept(mp_obj_t self)
{
    pys *s; char ip[16]; int port, e;
    AGAIN(e, pys_accept(sock_of(self), &s, ip, &port));
    check(e);
    return pair(new_sock(s, 1), addr_obj(ip, port));
}
static MP_DEFINE_CONST_FUN_OBJ_1(sock_accept_obj, sock_accept);
static mp_uint_t sock_read(mp_obj_t self, void *b, mp_uint_t n, int *err)
{
    long k;
    AGAIN(k, pys_recv(sock_of(self), b, n));
    if (k < 0) { *err = (int)-k; return MP_STREAM_ERROR; }
    return (mp_uint_t)k;
}
static mp_uint_t sock_write(mp_obj_t self, const void *b, mp_uint_t n, int *err)
{
    long k;
    AGAIN(k, pys_send(sock_of(self), b, n));
    if (k < 0) { *err = (int)-k; return MP_STREAM_ERROR; }
    return (mp_uint_t)k;
}
static mp_uint_t sock_ioctl(mp_obj_t self, mp_uint_t req, uintptr_t arg, int *err)
{
    sock_t *s = MP_OBJ_TO_PTR(self);
    if (req == MP_STREAM_CLOSE) { if (s->s) pys_close(s->s); s->s = NULL; return 0; }
    if (req == MP_STREAM_POLL) {
        if (!s->s) return MP_STREAM_POLL_NVAL;
        const int k = pys_ready(s->s, !!(arg & MP_STREAM_POLL_RD), !!(arg & MP_STREAM_POLL_WR));
        return (k & 1 ? MP_STREAM_POLL_RD : 0) | (k & 2 ? MP_STREAM_POLL_WR : 0) | (k & 4 ? MP_STREAM_POLL_HUP : 0);
    }
    if (req == MP_STREAM_GET_FILENO && s->s) return (mp_uint_t)pys_fd(s->s);
    if (req == MP_STREAM_FLUSH) return 0;
    *err = EINVAL;
    return MP_STREAM_ERROR;
}
static mp_obj_t sock_recv(size_t n, const mp_obj_t *a)
{
    vstr_t v;
    const int want = mp_obj_get_int(a[1]);
    (void)n;
    vstr_init_len(&v, want < 0 ? 0 : want > 65536 ? 65536 : (size_t)want);
    long k;
    AGAIN(k, pys_recv(sock_of(a[0]), v.buf, v.len));
    if (k < 0) py_raise_os((int)k, NULL);
    v.len = (size_t)k;
    return mp_obj_new_bytes_from_vstr(&v);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(sock_recv_obj, 2, 3, sock_recv);
static mp_obj_t sock_recvfrom(size_t n, const mp_obj_t *a)
{
    vstr_t v;
    const int want = mp_obj_get_int(a[1]);
    (void)n;
    vstr_init_len(&v, want < 0 ? 0 : want > 65536 ? 65536 : (size_t)want);
    long k; char ip[16]; int port;
    AGAIN(k, pys_recvfrom(sock_of(a[0]), v.buf, v.len, ip, &port));
    if (k < 0) py_raise_os((int)k, NULL);
    v.len = (size_t)k;
    return pair(mp_obj_new_bytes_from_vstr(&v), addr_obj(ip, port));
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(sock_recvfrom_obj, 2, 3, sock_recvfrom);
static mp_obj_t sock_send(mp_obj_t self, mp_obj_t data)
{
    mp_buffer_info_t b;
    mp_get_buffer_raise(data, &b, MP_BUFFER_READ);
    long k;
    AGAIN(k, pys_send(sock_of(self), b.buf, b.len));
    if (k < 0) py_raise_os((int)k, NULL);
    return mp_obj_new_int(k);
}
static MP_DEFINE_CONST_FUN_OBJ_2(sock_send_obj, sock_send);
static mp_obj_t sock_sendall(mp_obj_t self, mp_obj_t data)
{
    mp_buffer_info_t b;
    mp_get_buffer_raise(data, &b, MP_BUFFER_READ);
    for (size_t at = 0; at < b.len;) {
        long k;
        AGAIN(k, pys_send(sock_of(self), (const char *)b.buf + at, b.len - at));
        if (k < 0) py_raise_os((int)k, NULL);
        at += (size_t)k;
    }
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(sock_sendall_obj, sock_sendall);
static mp_obj_t sock_sendto(size_t n, const mp_obj_t *a)
{
    mp_buffer_info_t b;
    const char *h; int p; long k;
    mp_get_buffer_raise(a[1], &b, MP_BUFFER_READ);
    address(a[n - 1], &h, &p);
    AGAIN(k, pys_sendto(sock_of(a[0]), b.buf, b.len, h, p));
    if (k < 0) py_raise_os((int)k, NULL);
    return mp_obj_new_int(k);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(sock_sendto_obj, 3, 4, sock_sendto);
static mp_obj_t sock_settimeout(mp_obj_t self, mp_obj_t t) { pys_timeout(sock_of(self), t == mp_const_none ? -1 : (int)(mp_obj_get_float(t) * 1000 + 0.5)); return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_2(sock_settimeout_obj, sock_settimeout);
static mp_obj_t sock_setblocking(mp_obj_t self, mp_obj_t on) { pys_timeout(sock_of(self), mp_obj_is_true(on) ? -1 : 0); return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_2(sock_setblocking_obj, sock_setblocking);
static mp_obj_t sock_setsockopt(size_t n, const mp_obj_t *a) { (void)n; if (mp_obj_is_int(a[3])) pys_opt(sock_of(a[0]), mp_obj_get_int(a[2]), mp_obj_get_int(a[3])); return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(sock_setsockopt_obj, 4, 4, sock_setsockopt);
static mp_obj_t sock_name(mp_obj_t self, int peer) { char ip[16]; int port; check(pys_name(sock_of(self), peer, ip, &port)); return addr_obj(ip, port); }
static mp_obj_t sock_getsockname(mp_obj_t self) { return sock_name(self, 0); }
static MP_DEFINE_CONST_FUN_OBJ_1(sock_getsockname_obj, sock_getsockname);
static mp_obj_t sock_getpeername(mp_obj_t self) { return sock_name(self, 1); }
static MP_DEFINE_CONST_FUN_OBJ_1(sock_getpeername_obj, sock_getpeername);
static mp_obj_t sock_shutdown(mp_obj_t self, mp_obj_t how) { check(pys_shutdown(sock_of(self), mp_obj_get_int(how))); return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_2(sock_shutdown_obj, sock_shutdown);
static mp_obj_t sock_fileno(mp_obj_t self) { sock_t *s = MP_OBJ_TO_PTR(self); return MP_OBJ_NEW_SMALL_INT(s->s ? pys_fd(s->s) : -1); }
static MP_DEFINE_CONST_FUN_OBJ_1(sock_fileno_obj, sock_fileno);
static mp_obj_t sock_makefile(size_t n, const mp_obj_t *a) { (void)n; return a[0]; }
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(sock_makefile_obj, 1, 3, sock_makefile);
static mp_obj_t sock_tls(mp_obj_t self, mp_obj_t host, mp_obj_t verify)
{
    char why[160] = "";
    int e;
    AGAIN(e, pys_tls(sock_of(self), mp_obj_str_get_str(host), mp_obj_is_true(verify), why, sizeof why));
    if (e < 0) {
        if (!*why) py_raise_os(e, NULL);
        mp_obj_t a[2] = {MP_OBJ_NEW_SMALL_INT(1), mp_obj_new_str(why, strlen(why))};
        nlr_raise(mp_obj_exception_make_new(&mp_type_OSError, 2, 0, a));
    }
    return self;
}
static MP_DEFINE_CONST_FUN_OBJ_3(sock_tls_obj, sock_tls);
static mp_obj_t sock_tls_info(mp_obj_t self) { char b[400]; const int n = pys_tls_info(sock_of(self), b, sizeof b); return n < 0 ? mp_const_none : mp_obj_new_str(b, (size_t)n); }
static MP_DEFINE_CONST_FUN_OBJ_1(sock_tls_info_obj, sock_tls_info);
static const mp_rom_map_elem_t sock_table[] = {
    {MP_ROM_QSTR(MP_QSTR_connect), MP_ROM_PTR(&sock_connect_obj)}, {MP_ROM_QSTR(MP_QSTR_connect_ex), MP_ROM_PTR(&sock_connect_ex_obj)},
    {MP_ROM_QSTR(MP_QSTR_bind), MP_ROM_PTR(&sock_bind_obj)}, {MP_ROM_QSTR(MP_QSTR_listen), MP_ROM_PTR(&sock_listen_obj)},
    {MP_ROM_QSTR(MP_QSTR_accept), MP_ROM_PTR(&sock_accept_obj)}, {MP_ROM_QSTR(MP_QSTR_recv), MP_ROM_PTR(&sock_recv_obj)},
    {MP_ROM_QSTR(MP_QSTR_recvfrom), MP_ROM_PTR(&sock_recvfrom_obj)}, {MP_ROM_QSTR(MP_QSTR_recv_into), MP_ROM_PTR(&mp_stream_readinto1_obj)},
    {MP_ROM_QSTR(MP_QSTR_send), MP_ROM_PTR(&sock_send_obj)}, {MP_ROM_QSTR(MP_QSTR_sendall), MP_ROM_PTR(&sock_sendall_obj)},
    {MP_ROM_QSTR(MP_QSTR_sendto), MP_ROM_PTR(&sock_sendto_obj)}, {MP_ROM_QSTR(MP_QSTR_settimeout), MP_ROM_PTR(&sock_settimeout_obj)},
    {MP_ROM_QSTR(MP_QSTR_setblocking), MP_ROM_PTR(&sock_setblocking_obj)}, {MP_ROM_QSTR(MP_QSTR_setsockopt), MP_ROM_PTR(&sock_setsockopt_obj)},
    {MP_ROM_QSTR(MP_QSTR_getsockname), MP_ROM_PTR(&sock_getsockname_obj)}, {MP_ROM_QSTR(MP_QSTR_getpeername), MP_ROM_PTR(&sock_getpeername_obj)},
    {MP_ROM_QSTR(MP_QSTR_shutdown), MP_ROM_PTR(&sock_shutdown_obj)}, {MP_ROM_QSTR(MP_QSTR_fileno), MP_ROM_PTR(&sock_fileno_obj)},
    {MP_ROM_QSTR(MP_QSTR_makefile), MP_ROM_PTR(&sock_makefile_obj)}, {MP_ROM_QSTR(MP_QSTR_starttls), MP_ROM_PTR(&sock_tls_obj)},
    {MP_ROM_QSTR(MP_QSTR_tlsinfo), MP_ROM_PTR(&sock_tls_info_obj)}, {MP_ROM_QSTR(MP_QSTR_read), MP_ROM_PTR(&mp_stream_read_obj)},
    {MP_ROM_QSTR(MP_QSTR_readinto), MP_ROM_PTR(&mp_stream_readinto_obj)}, {MP_ROM_QSTR(MP_QSTR_readline), MP_ROM_PTR(&mp_stream_unbuffered_readline_obj)},
    {MP_ROM_QSTR(MP_QSTR_write), MP_ROM_PTR(&mp_stream_write_obj)}, {MP_ROM_QSTR(MP_QSTR_close), MP_ROM_PTR(&mp_stream_close_obj)},
    {MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&mp_stream_close_obj)}, {MP_ROM_QSTR(MP_QSTR___enter__), MP_ROM_PTR(&mp_identity_obj)},
    {MP_ROM_QSTR(MP_QSTR___exit__), MP_ROM_PTR(&file_exit_obj)},
};
static MP_DEFINE_CONST_DICT(sock_dict, sock_table);
static const mp_stream_p_t sock_p = {.read = sock_read, .write = sock_write, .ioctl = sock_ioctl};
static MP_DEFINE_CONST_OBJ_TYPE(sock_type, MP_QSTR_socket, MP_TYPE_FLAG_NONE, make_new, sock_make, protocol, &sock_p, locals_dict, &sock_dict);

// ---------------------------------------------------------------- digests
typedef struct { mp_obj_base_t base; pyh *h; int size; qstr name; } hash_t;
static const mp_obj_type_t hash_type;
static mp_obj_t hash_update(mp_obj_t self, mp_obj_t data)
{
    hash_t *h = MP_OBJ_TO_PTR(self);
    mp_buffer_info_t b;
    mp_get_buffer_raise(data, &b, MP_BUFFER_READ);
    if (h->h) pyh_update(h->h, b.buf, b.len);
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(hash_update_obj, hash_update);
static mp_obj_t hash_digest(mp_obj_t self) { hash_t *h = MP_OBJ_TO_PTR(self); uint8_t d[64]; return mp_obj_new_bytes(d, (size_t)pyh_digest(h->h, d)); }
static MP_DEFINE_CONST_FUN_OBJ_1(hash_digest_obj, hash_digest);
static mp_obj_t hash_hexdigest(mp_obj_t self)
{
    hash_t *h = MP_OBJ_TO_PTR(self);
    uint8_t d[64];
    char x[128];
    const int n = pyh_digest(h->h, d);
    for (int i = 0; i < n; i++) x[2 * i] = "0123456789abcdef"[d[i] >> 4], x[2 * i + 1] = "0123456789abcdef"[d[i] & 15];
    return mp_obj_new_str(x, (size_t)n * 2);
}
static MP_DEFINE_CONST_FUN_OBJ_1(hash_hexdigest_obj, hash_hexdigest);
static mp_obj_t hash_del(mp_obj_t self) { hash_t *h = MP_OBJ_TO_PTR(self); if (h->h) pyh_free(h->h); h->h = NULL; return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_1(hash_del_obj, hash_del);
static void hash_attr(mp_obj_t self, qstr a, mp_obj_t *dest)
{
    hash_t *h = MP_OBJ_TO_PTR(self);
    if (dest[0] != MP_OBJ_NULL) return;
    if (a == MP_QSTR_digest_size) dest[0] = MP_OBJ_NEW_SMALL_INT(h->size);
    else if (a == MP_QSTR_block_size) dest[0] = MP_OBJ_NEW_SMALL_INT(h->size > 32 ? 128 : 64);
    else if (a == MP_QSTR_name) dest[0] = MP_OBJ_NEW_QSTR(h->name);
    else dest[1] = MP_OBJ_SENTINEL;
}
static const mp_rom_map_elem_t hash_table[] = {
    {MP_ROM_QSTR(MP_QSTR_update), MP_ROM_PTR(&hash_update_obj)}, {MP_ROM_QSTR(MP_QSTR_digest), MP_ROM_PTR(&hash_digest_obj)},
    {MP_ROM_QSTR(MP_QSTR_hexdigest), MP_ROM_PTR(&hash_hexdigest_obj)}, {MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&hash_del_obj)},
};
static MP_DEFINE_CONST_DICT(hash_dict, hash_table);
static MP_DEFINE_CONST_OBJ_TYPE(hash_type, MP_QSTR_hash, MP_TYPE_FLAG_NONE, attr, hash_attr, locals_dict, &hash_dict);
static mp_obj_t t_hash(size_t n, const mp_obj_t *a)
{
    int size;
    hash_t *o = mp_obj_malloc_with_finaliser(hash_t, &hash_type);
    o->h = NULL, o->name = mp_obj_str_get_qstr(a[0]);
    o->h = pyh_new(qstr_str(o->name), &size);
    if (!o->h) mp_raise_ValueError(MP_ERROR_TEXT("unsupported hash type"));
    o->size = size;
    if (n > 1) hash_update(MP_OBJ_FROM_PTR(o), a[1]);
    return MP_OBJ_FROM_PTR(o);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(t_hash_obj, 1, 2, t_hash);

// ---------------------------------------------------------------- regular expressions: lib/re.py is the rest of it
MP_DEFINE_CONST_OBJ_TYPE(regex_error, MP_QSTR_error, MP_TYPE_FLAG_NONE, make_new, mp_obj_exception_make_new, print, mp_obj_exception_print, attr, mp_obj_exception_attr, parent, &mp_type_Exception);
typedef struct { mp_obj_base_t base; pyx *x; bool bytes; } regex_t;
static const mp_obj_type_t regex_type;
static mp_obj_t t_regex(mp_obj_t pat, mp_obj_t flags)
{
    char err[120];
    size_t n;
    const char *p = mp_obj_str_get_data(pat, &n);
    regex_t *o = mp_obj_malloc_with_finaliser(regex_t, &regex_type);
    o->bytes = !mp_obj_is_str(pat);
    o->x = pyx_new(p, n, (mp_obj_get_int(flags) & 0xFFFF) | (o->bytes ? 1 << 16 : 0), err, sizeof err);
    if (!o->x) mp_raise_msg_varg(&regex_error, MP_ERROR_TEXT("%s"), err);
    return MP_OBJ_FROM_PTR(o);
}
static MP_DEFINE_CONST_FUN_OBJ_2(t_regex_obj, t_regex);
static mp_obj_t regex_exec(size_t n, const mp_obj_t *a)   // text, from which byte, mode
{
    (void)n;
    regex_t *o = MP_OBJ_TO_PTR(a[0]);
    long caps[201];
    size_t len;
    if (mp_obj_is_str(a[1]) == o->bytes) mp_raise_TypeError(o->bytes ? MP_ERROR_TEXT("cannot use a bytes pattern on a string-like object") : MP_ERROR_TEXT("expected string or bytes-like object"));
    const char *s = mp_obj_str_get_data(a[1], &len);
    int r;
    while ((r = pyx_exec(o->x, s, len, (size_t)mp_obj_get_int(a[2]), mp_obj_get_int(a[3]), caps)) == -EINTR) pending();
    if (r < 0) mp_raise_msg(&mp_type_RuntimeError, MP_ERROR_TEXT("the pattern has too many ways to match this"));
    if (!r) return mp_const_none;
    const int k = 2 * (pyx_groups(o->x) + 1) + 1;   // and which group ended last
    mp_obj_tuple_t *t = MP_OBJ_TO_PTR(mp_obj_new_tuple((size_t)k, NULL));
    for (int i = 0; i < k; i++) t->items[i] = MP_OBJ_NEW_SMALL_INT(caps[i]);
    return MP_OBJ_FROM_PTR(t);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(regex_exec_obj, 4, 4, regex_exec);
static mp_obj_t regex_groups(mp_obj_t o) { return MP_OBJ_NEW_SMALL_INT(pyx_groups(((regex_t *)MP_OBJ_TO_PTR(o))->x)); }
static MP_DEFINE_CONST_FUN_OBJ_1(regex_groups_obj, regex_groups);
static mp_obj_t regex_flags(mp_obj_t o) { return MP_OBJ_NEW_SMALL_INT(pyx_flags(((regex_t *)MP_OBJ_TO_PTR(o))->x)); }
static MP_DEFINE_CONST_FUN_OBJ_1(regex_flags_obj, regex_flags);
static mp_obj_t regex_names(mp_obj_t o)
{
    mp_obj_t d = mp_obj_new_dict(0);
    const char *name;
    for (int i = 0, g; (g = pyx_name(((regex_t *)MP_OBJ_TO_PTR(o))->x, i, &name)) >= 0; i++) mp_obj_dict_store(d, mp_obj_new_str(name, strlen(name)), MP_OBJ_NEW_SMALL_INT(g));
    return d;
}
static MP_DEFINE_CONST_FUN_OBJ_1(regex_names_obj, regex_names);
static mp_obj_t regex_del(mp_obj_t self) { regex_t *o = MP_OBJ_TO_PTR(self); if (o->x) pyx_free(o->x); o->x = NULL; return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_1(regex_del_obj, regex_del);
static const mp_rom_map_elem_t regex_table[] = {
    {MP_ROM_QSTR(MP_QSTR_exec), MP_ROM_PTR(&regex_exec_obj)}, {MP_ROM_QSTR(MP_QSTR_groups), MP_ROM_PTR(&regex_groups_obj)}, {MP_ROM_QSTR(MP_QSTR_flags), MP_ROM_PTR(&regex_flags_obj)},
    {MP_ROM_QSTR(MP_QSTR_names), MP_ROM_PTR(&regex_names_obj)}, {MP_ROM_QSTR(MP_QSTR___del__), MP_ROM_PTR(&regex_del_obj)},
};
static MP_DEFINE_CONST_DICT(regex_dict, regex_table);
static MP_DEFINE_CONST_OBJ_TYPE(regex_type, MP_QSTR_regex, MP_TYPE_FLAG_NONE, locals_dict, &regex_dict);
// a text by its bytes: a piece of it, how many characters begin before one, where the n-th character begins
static mp_obj_t t_cut(mp_obj_t s, mp_obj_t a, mp_obj_t b)
{
    size_t n;
    const char *p = mp_obj_str_get_data(s, &n);
    const size_t x = (size_t)mp_obj_get_int(a), y = (size_t)mp_obj_get_int(b);
    if (x > y || y > n) mp_raise_ValueError(NULL);
    return mp_obj_is_str(s) ? mp_obj_new_str(p + x, y - x) : mp_obj_new_bytes((const byte *)p + x, y - x);
}
static MP_DEFINE_CONST_FUN_OBJ_3(t_cut_obj, t_cut);
static mp_obj_t t_chars(mp_obj_t s, mp_obj_t at)
{
    size_t n;
    const char *p = mp_obj_str_get_data(s, &n);
    const mp_int_t a = mp_obj_get_int(at);
    return a <= 0 || !mp_obj_is_str(s) ? at : MP_OBJ_NEW_SMALL_INT(utf8_charlen((const byte *)p, (size_t)a > n ? n : (size_t)a));
}
static MP_DEFINE_CONST_FUN_OBJ_2(t_chars_obj, t_chars);
static mp_obj_t t_bytes(mp_obj_t s, mp_obj_t at)
{
    size_t n, i = 0;
    const char *p = mp_obj_str_get_data(s, &n);
    mp_int_t a = mp_obj_get_int(at);
    if (a < 0) a = 0;
    if (!mp_obj_is_str(s)) return MP_OBJ_NEW_SMALL_INT((size_t)a > n ? n : (size_t)a);
    for (; a && i < n; a--) for (i++; i < n && ((unsigned char)p[i] & 0xC0) == 0x80; i++) {}
    return MP_OBJ_NEW_SMALL_INT(i);
}
static MP_DEFINE_CONST_FUN_OBJ_2(t_bytes_obj, t_bytes);

// ---------------------------------------------------------------- the module
MP_DECLARE_CONST_FUN_OBJ_1(py_atexit_obj);
static mp_obj_t t_stat(mp_obj_t path, mp_obj_t follow)
{
    struct py_stat s;
    check_for(py_stat(mp_obj_str_get_str(path), &s, mp_obj_is_true(follow)), path);
    mp_obj_t v[10] = {mp_obj_new_int_from_uint(s.mode), mp_obj_new_int_from_ull(s.ino), MP_OBJ_NEW_SMALL_INT(0), MP_OBJ_NEW_SMALL_INT(s.nlink), mp_obj_new_int_from_uint(s.uid),
        mp_obj_new_int_from_uint(s.gid), mp_obj_new_int_from_ull(s.size), mp_obj_new_int_from_ll(s.mtime), mp_obj_new_int_from_ll(s.mtime), mp_obj_new_int_from_ll(s.mtime)};
    return mp_obj_new_tuple(10, v);
}
static MP_DEFINE_CONST_FUN_OBJ_2(t_stat_obj, t_stat);
// The names come from C++, where Python may not run out of memory: they are gathered first.
typedef struct { char *b; size_t n, cap; } names_t;
static void name_in(void *d, const char *s, size_t n)
{
    names_t *v = d;
    if (v->n + n + 1 > v->cap) {
        const size_t c = (v->n + n + 1) * 2 + 256;
        char *b = realloc(v->b, c);
        if (!b) return;
        v->b = b, v->cap = c;
    }
    memcpy(v->b + v->n, s, n), v->b[v->n + n] = 0, v->n += n + 1;
}
static mp_obj_t names_out(names_t *v)
{
    mp_obj_t all = mp_const_none, list = mp_const_none;
    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        all = mp_obj_new_bytes((const byte *)(v->b ? v->b : ""), v->n);
        nlr_pop();
        free(v->b);
    } else { free(v->b); nlr_jump(nlr.ret_val); }
    list = mp_obj_new_list(0, NULL);
    size_t n;
    const char *b = mp_obj_str_get_data(all, &n);
    for (size_t i = 0; i < n;) { const size_t k = strlen(b + i); mp_obj_list_append(list, mp_obj_new_str(b + i, k)); i += k + 1; }
    return list;
}
static mp_obj_t t_listdir(mp_obj_t dir)
{
    names_t v = {0};
    const int e = py_list(mp_obj_str_get_str(dir), name_in, &v);
    if (e < 0) { free(v.b); check_for(e, dir); }
    return names_out(&v);
}
static MP_DEFINE_CONST_FUN_OBJ_1(t_listdir_obj, t_listdir);
static mp_obj_t t_environ(void) { names_t v = {0}; py_environ(name_in, &v); return names_out(&v); }
static MP_DEFINE_CONST_FUN_OBJ_0(t_environ_obj, t_environ);
static mp_obj_t t_path(size_t n, const mp_obj_t *a)   // what, a path, another, a number
{
    const int e = py_path(*mp_obj_str_get_str(a[0]), mp_obj_str_get_str(a[1]), n > 2 && a[2] != mp_const_none ? mp_obj_str_get_str(a[2]) : NULL, n > 3 ? (long)mp_obj_get_int(a[3]) : 0);
    check_for(e, a[1]);
    return MP_OBJ_NEW_SMALL_INT(e);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(t_path_obj, 2, 4, t_path);
static mp_obj_t t_text(mp_obj_t op, mp_obj_t a)   // None: there's none
{
    char b[512];
    const int n = py_text(*mp_obj_str_get_str(op), mp_obj_str_get_str(a), b, sizeof b);
    if (n == PY_NONE) return mp_const_none;
    check_for(n, a);
    return mp_obj_new_str(b, (size_t)n);
}
static MP_DEFINE_CONST_FUN_OBJ_2(t_text_obj, t_text);
static mp_obj_t t_env(mp_obj_t name, mp_obj_t val) { const bool un = val == mp_const_none; check(py_env(un ? 'u' : 's', mp_obj_str_get_str(name), un ? "" : mp_obj_str_get_str(val))); return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_2(t_env_obj, t_env);
static mp_obj_t t_id(mp_obj_t what) { return MP_OBJ_NEW_SMALL_INT(py_ids(mp_obj_get_int(what))); }
static MP_DEFINE_CONST_FUN_OBJ_1(t_id_obj, t_id);
static mp_obj_t t_urandom(mp_obj_t n) { vstr_t v; vstr_init_len(&v, (size_t)mp_obj_get_int(n)); py_random(v.buf, v.len); return mp_obj_new_bytes_from_vstr(&v); }
static MP_DEFINE_CONST_FUN_OBJ_1(t_urandom_obj, t_urandom);

// programs: run(cmd, input or None, out, err, timeout ms) -> (status, out, err); spawn; wait
static mp_obj_t t_run(size_t n, const mp_obj_t *a)
{
    (void)n;
    struct py_run r = {0};
    r.cmd = mp_obj_str_get_str(a[0]);
    mp_buffer_info_t b = {0};
    if (a[1] != mp_const_none) { mp_get_buffer_raise(a[1], &b, MP_BUFFER_READ); r.in = b.buf ? b.buf : "", r.in_n = b.len; }
    r.out = mp_obj_get_int(a[2]), r.err = mp_obj_get_int(a[3]), r.timeout_ms = mp_obj_get_int(a[4]);
    const int e = py_run(&r);
    mp_obj_t v[3] = {MP_OBJ_NEW_SMALL_INT(r.status), mp_const_none, mp_const_none};
    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        if (r.o) v[1] = mp_obj_new_bytes((const byte *)r.o, r.o_n);
        if (r.e) v[2] = mp_obj_new_bytes((const byte *)r.e, r.e_n);
        nlr_pop();
        free(r.o), free(r.e);
    } else { free(r.o), free(r.e); nlr_jump(nlr.ret_val); }
    if (e == -EINTR) pending();
    check(e);
    return mp_obj_new_tuple(3, v);
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(t_run_obj, 5, 5, t_run);
static pyf *handed(mp_obj_t o) { if (o == mp_const_none) return NULL; return file_of(o)->f; }
static mp_obj_t t_spawn(size_t n, const mp_obj_t *a) { (void)n; const int e = py_spawn(mp_obj_str_get_str(a[0]), handed(a[1]), handed(a[2]), handed(a[3]), mp_obj_is_true(a[4])); check(e); return MP_OBJ_NEW_SMALL_INT(e); }
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(t_spawn_obj, 5, 5, t_spawn);
static mp_obj_t t_wait(mp_obj_t pid, mp_obj_t nohang)
{
    int st = 0, e;
    AGAIN(e, py_wait(mp_obj_get_int(pid), mp_obj_is_true(nohang), &st));
    check(e);
    return e ? MP_OBJ_NEW_SMALL_INT(st) : mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_2(t_wait_obj, t_wait);
static mp_obj_t t_kill(mp_obj_t pid, mp_obj_t sig) { check(py_kill(mp_obj_get_int(pid), mp_obj_get_int(sig))); pending(); return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_2(t_kill_obj, t_kill);
static mp_obj_t t_pipe(void) { pyf *r, *w; check(pyf_pipe(&r, &w)); mp_obj_t a = new_file(r, false, true, false, MP_QSTR_pipe); return pair(a, new_file(w, false, false, true, MP_QSTR_pipe)); }
static MP_DEFINE_CONST_FUN_OBJ_0(t_pipe_obj, t_pipe);
static mp_obj_t t_text_file(mp_obj_t f) { file_t *a = file_of(f), *o = MP_OBJ_TO_PTR(new_file(a->f, true, a->rd, a->wr, a->name)); a->f = NULL, a->open = false; return MP_OBJ_FROM_PTR(o); }   // the same, as text
static MP_DEFINE_CONST_FUN_OBJ_1(t_text_file_obj, t_text_file);

// time
#include <time.h>
#include <sys/time.h>
static mp_obj_t t_now(void) { struct timeval t; gettimeofday(&t, NULL); return mp_obj_new_float((mp_float_t)t.tv_sec + (mp_float_t)t.tv_usec / 1e6); }
static MP_DEFINE_CONST_FUN_OBJ_0(t_now_obj, t_now);
static mp_obj_t t_time_ns(void) { struct timeval t; gettimeofday(&t, NULL); return mp_obj_new_int_from_ll((long long)t.tv_sec * 1000000000 + (long long)t.tv_usec * 1000); }
static MP_DEFINE_CONST_FUN_OBJ_0(t_time_ns_obj, t_time_ns);
static mp_obj_t t_us(void) { return mp_obj_new_int_from_ull(py_us()); }
static MP_DEFINE_CONST_FUN_OBJ_0(t_us_obj, t_us);
static mp_obj_t t_perf(void) { return mp_obj_new_float((mp_float_t)py_us() / 1e6); }
static MP_DEFINE_CONST_FUN_OBJ_0(t_perf_obj, t_perf);
static mp_obj_t t_broken(mp_obj_t when, mp_obj_t local)   // year month day hour minute second weekday(Monday 0) yearday(1..) dst
{
    const time_t t = (time_t)mp_obj_get_ll(when);
    struct tm m;
    if (mp_obj_is_true(local)) localtime_r(&t, &m); else gmtime_r(&t, &m);
    const int v[9] = {m.tm_year + 1900, m.tm_mon + 1, m.tm_mday, m.tm_hour, m.tm_min, m.tm_sec, (m.tm_wday + 6) % 7, m.tm_yday + 1, m.tm_isdst};
    mp_obj_t o[9];
    for (int i = 0; i < 9; i++) o[i] = MP_OBJ_NEW_SMALL_INT(v[i]);
    return mp_obj_new_tuple(9, o);
}
static MP_DEFINE_CONST_FUN_OBJ_2(t_broken_obj, t_broken);
static void tm_of(mp_obj_t o, struct tm *m)
{
    size_t n;
    mp_obj_t *v;
    mp_obj_get_array(o, &n, &v);
    if (n < 6) mp_raise_TypeError(MP_ERROR_TEXT("a time has 9 parts"));
    memset(m, 0, sizeof *m);
    m->tm_year = mp_obj_get_int(v[0]) - 1900, m->tm_mon = mp_obj_get_int(v[1]) - 1, m->tm_mday = mp_obj_get_int(v[2]);
    m->tm_hour = mp_obj_get_int(v[3]), m->tm_min = mp_obj_get_int(v[4]), m->tm_sec = mp_obj_get_int(v[5]);
    m->tm_wday = n > 6 ? (mp_obj_get_int(v[6]) + 1) % 7 : 0, m->tm_yday = n > 7 ? mp_obj_get_int(v[7]) - 1 : 0, m->tm_isdst = n > 8 ? mp_obj_get_int(v[8]) : -1;
}
static mp_obj_t t_mktime(mp_obj_t o) { struct tm m; tm_of(o, &m); return mp_obj_new_int_from_ll((long long)mktime(&m)); }
static MP_DEFINE_CONST_FUN_OBJ_1(t_mktime_obj, t_mktime);
static mp_obj_t t_strftime(mp_obj_t f, mp_obj_t o)
{
    struct tm m;
    char b[256];
    tm_of(o, &m);
    return mp_obj_new_str(b, strftime(b, sizeof b, mp_obj_str_get_str(f), &m));
}
static MP_DEFINE_CONST_FUN_OBJ_2(t_strftime_obj, t_strftime);
static mp_obj_t t_sleep(mp_obj_t s) { const mp_float_t v = mp_obj_get_float(s); if (v < 0) mp_raise_ValueError(MP_ERROR_TEXT("sleep length must be non-negative")); pyf_flush(NULL, 1); wait_ms((uint32_t)(v * 1000 + 0.5)); return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_1(t_sleep_obj, t_sleep);
static mp_obj_t t_sleep_ms(mp_obj_t ms) { const mp_int_t v = mp_obj_get_int(ms); pyf_flush(NULL, 1); wait_ms(v > 0 ? (uint32_t)v : 0); return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_1(t_sleep_ms_obj, t_sleep_ms);
static mp_obj_t t_sleep_us(mp_obj_t us) { const mp_int_t v = mp_obj_get_int(us); if (v > 0) mp_hal_delay_us((mp_uint_t)v); return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_1(t_sleep_us_obj, t_sleep_us);
#define TICKS_PERIOD ((mp_uint_t)MICROPY_PY_TIME_TICKS_PERIOD)
static mp_obj_t t_ticks_ms(void) { return MP_OBJ_NEW_SMALL_INT(mp_hal_ticks_ms() & (TICKS_PERIOD - 1)); }
static MP_DEFINE_CONST_FUN_OBJ_0(t_ticks_ms_obj, t_ticks_ms);
static mp_obj_t t_ticks_us(void) { return MP_OBJ_NEW_SMALL_INT(mp_hal_ticks_us() & (TICKS_PERIOD - 1)); }
static MP_DEFINE_CONST_FUN_OBJ_0(t_ticks_us_obj, t_ticks_us);
static mp_obj_t t_ticks_diff(mp_obj_t a, mp_obj_t b)
{
    const mp_uint_t e = MP_OBJ_SMALL_INT_VALUE(a), s = MP_OBJ_SMALL_INT_VALUE(b);
    return MP_OBJ_NEW_SMALL_INT((mp_int_t)((e - s + TICKS_PERIOD / 2) & (TICKS_PERIOD - 1)) - (mp_int_t)(TICKS_PERIOD / 2));
}
static MP_DEFINE_CONST_FUN_OBJ_2(t_ticks_diff_obj, t_ticks_diff);
static mp_obj_t t_ticks_add(mp_obj_t a, mp_obj_t b) { return MP_OBJ_NEW_SMALL_INT((MP_OBJ_SMALL_INT_VALUE(a) + mp_obj_get_int(b)) & (mp_int_t)(TICKS_PERIOD - 1)); }
static MP_DEFINE_CONST_FUN_OBJ_2(t_ticks_add_obj, t_ticks_add);

// the network and the deck
static mp_obj_t t_resolve(mp_obj_t host)
{
    char ip[16];
    const int e = py_resolve(mp_obj_str_get_str(host), ip);
    if (e < 0) {
        mp_obj_t a[2] = {MP_OBJ_NEW_SMALL_INT(-2), MP_OBJ_FROM_PTR(mp_obj_new_str("Name or service not known", 25))};
        nlr_raise(mp_obj_exception_make_new(&mp_type_OSError, 2, 0, a));
    }
    return mp_obj_new_str(ip, strlen(ip));
}
static MP_DEFINE_CONST_FUN_OBJ_1(t_resolve_obj, t_resolve);
static mp_obj_t t_ping(mp_obj_t host, mp_obj_t ms, mp_obj_t seq)   // (ms, ttl, address) or None
{
    uint32_t us;
    int ttl, e;
    char ip[16];
    AGAIN(e, py_ping(mp_obj_str_get_str(host), mp_obj_get_int(ms), mp_obj_get_int(seq), &us, &ttl, ip));
    if (e == -ETIMEDOUT) return mp_const_none;
    check_for(e, host);
    mp_obj_t v[3] = {mp_obj_new_float(us / (mp_float_t)1000), MP_OBJ_NEW_SMALL_INT(ttl), mp_obj_new_str(ip, strlen(ip))};
    return mp_obj_new_tuple(3, v);
}
static MP_DEFINE_CONST_FUN_OBJ_3(t_ping_obj, t_ping);
static mp_obj_t t_wifi(void) { vstr_t v; vstr_init_len(&v, 4096); const int n = py_wifi(v.buf, v.len); if (n == -EINTR) pending(); check(n); v.len = (size_t)n; return mp_obj_new_str_from_vstr(&v); }
static MP_DEFINE_CONST_FUN_OBJ_0(t_wifi_obj, t_wifi);
static mp_obj_t t_fdread(mp_obj_t fd, mp_obj_t n)   // what there is, up to n bytes
{
    vstr_t v;
    vstr_init_len(&v, (size_t)mp_obj_get_uint(n));
    const long k = pyf_read(NULL, mp_obj_get_int(fd), v.buf, v.len);
    if (k < 0) { mp_handle_pending(true); py_raise_os((int)-k, NULL); }
    v.len = (size_t)k;
    return mp_obj_new_bytes_from_vstr(&v);
}
static MP_DEFINE_CONST_FUN_OBJ_2(t_fdread_obj, t_fdread);
static mp_obj_t t_fdwrite(mp_obj_t fd, mp_obj_t data)
{
    mp_buffer_info_t b;
    mp_get_buffer_raise(data, &b, MP_BUFFER_READ);
    const long k = pyf_write(NULL, mp_obj_get_int(fd), b.buf, b.len);
    if (k < 0) { mp_handle_pending(true); py_raise_os((int)-k, NULL); }
    pyf_flush(NULL, mp_obj_get_int(fd));
    return mp_obj_new_int(k);
}
static MP_DEFINE_CONST_FUN_OBJ_2(t_fdwrite_obj, t_fdwrite);
static mp_obj_t t_isatty(mp_obj_t fd) { return mp_obj_new_bool(pyf_isatty(NULL, mp_obj_get_int(fd))); }
static MP_DEFINE_CONST_FUN_OBJ_1(t_isatty_obj, t_isatty);
static mp_obj_t t_picture(size_t n, const mp_obj_t *a)   // (pixels, w, h): over the terminal's text. (): the text again
{
    mp_buffer_info_t b = {0};
    int w = 0, h = 0;
    if (n == 3) {
        mp_get_buffer_raise(a[0], &b, MP_BUFFER_READ), w = mp_obj_get_int(a[1]), h = mp_obj_get_int(a[2]);
        if (w < 1 || h < 1 || w > 640 || h > 480 || b.len < (size_t)w * (size_t)h * 2) mp_raise_ValueError(MP_ERROR_TEXT("not a picture of that size"));
    }
    pyf_flush(NULL, 1);
    const int e = py_picture(n == 3 ? b.buf : NULL, w, h);
    if (e && n == 3) py_raise_os(-e, NULL);
    pending();
    return mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(t_picture_obj, 0, 3, t_picture);
static mp_obj_t t_key(mp_obj_t ms)   // a key's bytes as text, None if none came
{
    char b[8];
    int n;
    const int w = mp_obj_get_int(ms);
    AGAIN(n, py_key(b, sizeof b, w));
    check(n);
    return n ? mp_obj_new_str(b, (size_t)n) : mp_const_none;
}
static MP_DEFINE_CONST_FUN_OBJ_1(t_key_obj, t_key);
static mp_obj_t t_ask(void)   // a statement typed at a prompt like Python's own; None: Ctrl D
{
    vstr_t v;
    vstr_init(&v, 32);
    py_raw(1);
    nlr_buf_t nlr;
    if (nlr_push(&nlr)) { py_raw(0); nlr_jump(nlr.ret_val); }
    int c = readline(&v, ">>> ");
    while (!c && mp_repl_continue_with_input(vstr_null_terminated_str(&v))) {
        vstr_add_byte(&v, '\n');
        c = readline(&v, "... ");
        size_t k = v.len;
        while (k && v.buf[k - 1] == ' ') k--;
        if (k && v.buf[k - 1] == '\n') v.len = k;   // only its indentation: an empty line, which ends the block
    }
    nlr_pop();
    py_raw(0);
    if (c) mp_hal_stdout_tx_str("\n");
    if (c == CHAR_CTRL_C) mp_raise_type(&mp_type_KeyboardInterrupt);
    if (c) return mp_const_none;
    return mp_obj_new_str_from_vstr(&v);
}
static MP_DEFINE_CONST_FUN_OBJ_0(t_ask_obj, t_ask);
static mp_obj_t t_explain(mp_obj_t type, mp_obj_t text) { const char *s = py_explain(mp_obj_str_get_str(type), mp_obj_str_get_str(text)); return s ? mp_obj_new_str(s, strlen(s)) : mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_2(t_explain_obj, t_explain);
static mp_obj_t t_beep(mp_obj_t hz, mp_obj_t ms, mp_obj_t vol) { py_beep(mp_obj_get_int(hz), mp_obj_get_int(ms), mp_obj_get_int(vol)); return mp_const_none; }
static MP_DEFINE_CONST_FUN_OBJ_3(t_beep_obj, t_beep);
static mp_obj_t t_deck(mp_obj_t what) { return MP_OBJ_NEW_SMALL_INT(py_deck(mp_obj_get_int(what))); }
static MP_DEFINE_CONST_FUN_OBJ_1(t_deck_obj, t_deck);
static mp_obj_t t_tilt(void) { float g[6]; int e; AGAIN(e, py_tilt(g)); check(e); mp_obj_t v[6]; for (int i = 0; i < 6; i++) v[i] = mp_obj_new_float(g[i]); return mp_obj_new_tuple(6, v); }
static MP_DEFINE_CONST_FUN_OBJ_0(t_tilt_obj, t_tilt);
static mp_obj_t t_i2c(void) { uint8_t at[128]; const int n = py_i2c(at, 128); check(n); mp_obj_t l = mp_obj_new_list(0, NULL); for (int i = 0; i < n; i++) mp_obj_list_append(l, MP_OBJ_NEW_SMALL_INT(at[i])); return l; }
static MP_DEFINE_CONST_FUN_OBJ_0(t_i2c_obj, t_i2c);

static const mp_rom_map_elem_t tandem_table[] = {
    {MP_ROM_QSTR(MP_QSTR___name__), MP_ROM_QSTR(MP_QSTR__tandem)},
    {MP_ROM_QSTR(MP_QSTR_stat), MP_ROM_PTR(&t_stat_obj)}, {MP_ROM_QSTR(MP_QSTR_listdir), MP_ROM_PTR(&t_listdir_obj)}, {MP_ROM_QSTR(MP_QSTR_environ), MP_ROM_PTR(&t_environ_obj)},
    {MP_ROM_QSTR(MP_QSTR_path), MP_ROM_PTR(&t_path_obj)}, {MP_ROM_QSTR(MP_QSTR_text), MP_ROM_PTR(&t_text_obj)}, {MP_ROM_QSTR(MP_QSTR_env), MP_ROM_PTR(&t_env_obj)},
    {MP_ROM_QSTR(MP_QSTR_id), MP_ROM_PTR(&t_id_obj)}, {MP_ROM_QSTR(MP_QSTR_urandom), MP_ROM_PTR(&t_urandom_obj)},
    {MP_ROM_QSTR(MP_QSTR_run), MP_ROM_PTR(&t_run_obj)}, {MP_ROM_QSTR(MP_QSTR_spawn), MP_ROM_PTR(&t_spawn_obj)}, {MP_ROM_QSTR(MP_QSTR_wait), MP_ROM_PTR(&t_wait_obj)},
    {MP_ROM_QSTR(MP_QSTR_kill), MP_ROM_PTR(&t_kill_obj)}, {MP_ROM_QSTR(MP_QSTR_pipe), MP_ROM_PTR(&t_pipe_obj)}, {MP_ROM_QSTR(MP_QSTR_text_file), MP_ROM_PTR(&t_text_file_obj)},
    {MP_ROM_QSTR(MP_QSTR_time), MP_ROM_PTR(&t_now_obj)}, {MP_ROM_QSTR(MP_QSTR_time_ns), MP_ROM_PTR(&t_time_ns_obj)}, {MP_ROM_QSTR(MP_QSTR_us), MP_ROM_PTR(&t_us_obj)}, {MP_ROM_QSTR(MP_QSTR_perf_counter), MP_ROM_PTR(&t_perf_obj)},
    {MP_ROM_QSTR(MP_QSTR_broken), MP_ROM_PTR(&t_broken_obj)}, {MP_ROM_QSTR(MP_QSTR_mktime), MP_ROM_PTR(&t_mktime_obj)}, {MP_ROM_QSTR(MP_QSTR_strftime), MP_ROM_PTR(&t_strftime_obj)},
    {MP_ROM_QSTR(MP_QSTR_sleep), MP_ROM_PTR(&t_sleep_obj)}, {MP_ROM_QSTR(MP_QSTR_sleep_ms), MP_ROM_PTR(&t_sleep_ms_obj)}, {MP_ROM_QSTR(MP_QSTR_sleep_us), MP_ROM_PTR(&t_sleep_us_obj)},
    {MP_ROM_QSTR(MP_QSTR_ticks_ms), MP_ROM_PTR(&t_ticks_ms_obj)}, {MP_ROM_QSTR(MP_QSTR_ticks_us), MP_ROM_PTR(&t_ticks_us_obj)}, {MP_ROM_QSTR(MP_QSTR_ticks_diff), MP_ROM_PTR(&t_ticks_diff_obj)}, {MP_ROM_QSTR(MP_QSTR_ticks_add), MP_ROM_PTR(&t_ticks_add_obj)},
    {MP_ROM_QSTR(MP_QSTR_socket), MP_ROM_PTR(&sock_type)}, {MP_ROM_QSTR(MP_QSTR_resolve), MP_ROM_PTR(&t_resolve_obj)}, {MP_ROM_QSTR(MP_QSTR_ping), MP_ROM_PTR(&t_ping_obj)}, {MP_ROM_QSTR(MP_QSTR_wifi), MP_ROM_PTR(&t_wifi_obj)},
    {MP_ROM_QSTR(MP_QSTR_hash), MP_ROM_PTR(&t_hash_obj)},
    {MP_ROM_QSTR(MP_QSTR_regex), MP_ROM_PTR(&t_regex_obj)}, {MP_ROM_QSTR(MP_QSTR_regex_error), MP_ROM_PTR(&regex_error)}, {MP_ROM_QSTR(MP_QSTR_cut), MP_ROM_PTR(&t_cut_obj)},
    {MP_ROM_QSTR(MP_QSTR_chars), MP_ROM_PTR(&t_chars_obj)}, {MP_ROM_QSTR(MP_QSTR_bytes), MP_ROM_PTR(&t_bytes_obj)},
    {MP_ROM_QSTR(MP_QSTR_atexit), MP_ROM_PTR(&py_atexit_obj)}, {MP_ROM_QSTR(MP_QSTR_beep), MP_ROM_PTR(&t_beep_obj)},
    {MP_ROM_QSTR(MP_QSTR_picture), MP_ROM_PTR(&t_picture_obj)}, {MP_ROM_QSTR(MP_QSTR_key), MP_ROM_PTR(&t_key_obj)}, {MP_ROM_QSTR(MP_QSTR_ask), MP_ROM_PTR(&t_ask_obj)}, {MP_ROM_QSTR(MP_QSTR_explain), MP_ROM_PTR(&t_explain_obj)},
    {MP_ROM_QSTR(MP_QSTR_fdread), MP_ROM_PTR(&t_fdread_obj)}, {MP_ROM_QSTR(MP_QSTR_fdwrite), MP_ROM_PTR(&t_fdwrite_obj)}, {MP_ROM_QSTR(MP_QSTR_isatty), MP_ROM_PTR(&t_isatty_obj)}, {MP_ROM_QSTR(MP_QSTR_deck), MP_ROM_PTR(&t_deck_obj)}, {MP_ROM_QSTR(MP_QSTR_tilt), MP_ROM_PTR(&t_tilt_obj)}, {MP_ROM_QSTR(MP_QSTR_i2c), MP_ROM_PTR(&t_i2c_obj)},
};
static MP_DEFINE_CONST_DICT(tandem_dict, tandem_table);
const mp_obj_module_t py_module_tandem = {.base = {&mp_type_module}, .globals = (mp_obj_dict_t *)&tandem_dict};
MP_REGISTER_MODULE(MP_QSTR__tandem, py_module_tandem);

// ---------------------------------------------------------------- strings: what CPython has and MicroPython leaves out
static mp_obj_t same(mp_obj_t like, vstr_t *v) { return mp_obj_is_str(like) ? mp_obj_new_str_from_vstr(v) : mp_obj_new_bytes_from_vstr(v); }
static size_t letters(mp_obj_t s, const char *b, size_t n) { return mp_obj_is_str(s) ? utf8_charlen((const byte *)b, n) : n; }
static mp_obj_t pad(size_t n, const mp_obj_t *a, bool left)
{
    size_t len;
    const char *s = mp_obj_str_get_data(a[0], &len);
    const mp_int_t w = mp_obj_get_int(a[1]);
    const mp_int_t more = w - (mp_int_t)letters(a[0], s, len);
    if (more <= 0) return a[0];
    size_t fn = 1;
    const char *f = n > 2 ? mp_obj_str_get_data(a[2], &fn) : " ";
    vstr_t v;
    vstr_init(&v, len + (size_t)more * fn);
    if (!left) vstr_add_strn(&v, s, len);
    for (mp_int_t i = 0; i < more; i++) vstr_add_strn(&v, f, fn);
    if (left) vstr_add_strn(&v, s, len);
    return same(a[0], &v);
}
static mp_obj_t str_center(size_t n, const mp_obj_t *a)
{
    size_t len, fn = 1;
    const char *s = mp_obj_str_get_data(a[0], &len);
    const mp_int_t w = mp_obj_get_int(a[1]), more = w - (mp_int_t)letters(a[0], s, len);
    if (more <= 0) return a[0];
    const char *f = n > 2 ? mp_obj_str_get_data(a[2], &fn) : " ";
    const mp_int_t left = more / 2 + (more & w & 1);
    vstr_t v;
    vstr_init(&v, len + (size_t)more * fn);
    for (mp_int_t i = 0; i < left; i++) vstr_add_strn(&v, f, fn);
    vstr_add_strn(&v, s, len);
    for (mp_int_t i = left; i < more; i++) vstr_add_strn(&v, f, fn);
    return same(a[0], &v);
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(py_str_center_obj, 2, 3, str_center);
static mp_obj_t str_ljust(size_t n, const mp_obj_t *a) { return pad(n, a, false); }
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(py_str_ljust_obj, 2, 3, str_ljust);
static mp_obj_t str_rjust(size_t n, const mp_obj_t *a) { return pad(n, a, true); }
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(py_str_rjust_obj, 2, 3, str_rjust);
static mp_obj_t str_zfill(mp_obj_t o, mp_obj_t width)
{
    size_t len;
    const char *s = mp_obj_str_get_data(o, &len);
    const mp_int_t more = mp_obj_get_int(width) - (mp_int_t)letters(o, s, len);
    if (more <= 0) return o;
    const size_t sign = len && (*s == '-' || *s == '+');
    vstr_t v;
    vstr_init(&v, len + (size_t)more);
    vstr_add_strn(&v, s, sign);
    for (mp_int_t i = 0; i < more; i++) vstr_add_byte(&v, '0');
    vstr_add_strn(&v, s + sign, len - sign);
    return same(o, &v);
}
MP_DEFINE_CONST_FUN_OBJ_2(py_str_zfill_obj, str_zfill);
static mp_obj_t cased(mp_obj_t o, bool every)
{
    size_t len;
    const char *s = mp_obj_str_get_data(o, &len);
    vstr_t v;
    vstr_init(&v, len);
    bool in = false;
    for (size_t i = 0; i < len; i++) {
        const unsigned char c = (unsigned char)s[i], l = c | 32;
        const bool letter = l >= 'a' && l <= 'z';
        const bool big = every ? !in : !i;
        vstr_add_byte(&v, letter ? (byte)(big ? c & ~32 : l) : c);
        in = letter || c >= 0x80;
    }
    return same(o, &v);
}
static mp_obj_t str_title(mp_obj_t o) { return cased(o, true); }
MP_DEFINE_CONST_FUN_OBJ_1(py_str_title_obj, str_title);
static mp_obj_t str_capitalize(mp_obj_t o) { return cased(o, false); }
MP_DEFINE_CONST_FUN_OBJ_1(py_str_capitalize_obj, str_capitalize);
static mp_obj_t str_isalnum(mp_obj_t o)
{
    size_t len;
    const char *s = mp_obj_str_get_data(o, &len);
    for (size_t i = 0; i < len; i++) { const unsigned char c = (unsigned char)s[i], l = c | 32; if (!(c >= '0' && c <= '9') && !(l >= 'a' && l <= 'z') && c < 0x80) return mp_const_false; }
    return mp_obj_new_bool(len);
}
MP_DEFINE_CONST_FUN_OBJ_1(py_str_isalnum_obj, str_isalnum);
static mp_obj_t without(mp_obj_t o, mp_obj_t x, bool end)
{
    size_t n, k;
    const char *s = mp_obj_str_get_data(o, &n), *p = mp_obj_str_get_data(x, &k);
    if (!k || k > n || memcmp(end ? s + n - k : s, p, k)) return o;
    vstr_t v;
    vstr_init(&v, n - k + 1);
    vstr_add_strn(&v, end ? s : s + k, n - k);
    return same(o, &v);
}
static mp_obj_t str_removeprefix(mp_obj_t o, mp_obj_t x) { return without(o, x, false); }
MP_DEFINE_CONST_FUN_OBJ_2(py_str_removeprefix_obj, str_removeprefix);
static mp_obj_t str_removesuffix(mp_obj_t o, mp_obj_t x) { return without(o, x, true); }
MP_DEFINE_CONST_FUN_OBJ_2(py_str_removesuffix_obj, str_removesuffix);

static unichar other(unichar c, bool up)   // Latin, Greek and Cyrillic
{
    if (c < 128) return up ? unichar_toupper(c) : unichar_tolower(c);
    if (up) {
        if (c == 0xFF) return 0x178;
        if ((c >= 0xE0 && c <= 0xFE && c != 0xF7) || (c >= 0x3B1 && c <= 0x3C9 && c != 0x3C2) || (c >= 0x430 && c <= 0x44F)) return c - 32;
        if (c >= 0x450 && c <= 0x45F) return c - 80;
    } else {
        if ((c >= 0xC0 && c <= 0xDE && c != 0xD7) || (c >= 0x391 && c <= 0x3A9) || (c >= 0x410 && c <= 0x42F)) return c + 32;
        if (c >= 0x400 && c <= 0x40F) return c + 80;
    }
    if ((c >= 0x100 && c <= 0x137 && c != 0x130 && c != 0x131) || (c >= 0x14A && c <= 0x177)) return up ? c & ~1u : c | 1;
    if ((c >= 0x139 && c <= 0x148) || (c >= 0x179 && c <= 0x17E)) return up ? c - !(c & 1) : c + (c & 1);
    return c;
}
void *py_case(const char *s, size_t n, int up)
{
    vstr_t v;
    vstr_init(&v, n + 1);
    for (const byte *p = (const byte *)s, *end = p + n; p < end; p = utf8_next_char(p)) {
        const unichar c = utf8_get_char(p);
        if (c == 0xDF && up) vstr_add_str(&v, "SS"); else vstr_add_char(&v, other(c, up));
    }
    return mp_obj_new_str_from_vstr(&v);
}
void *py_step_slice(void *self, const uint8_t *b, size_t n, void *slice)
{
    const bool text = mp_obj_is_str(self);
    const size_t len = text ? utf8_charlen(b, n) : n;
    mp_bound_slice_t s;
    mp_obj_slice_indices(slice, (mp_int_t)len, &s);
    uint32_t *at = NULL;   // where each letter begins
    if (len != n) {
        at = m_new(uint32_t, len + 1);
        size_t k = 0;
        for (size_t i = 0; i < n; i++) if ((b[i] & 0xC0) != 0x80) at[k++] = (uint32_t)i;
        at[len] = (uint32_t)n;
    }
    vstr_t v;
    vstr_init(&v, 16);
    for (mp_int_t i = (mp_int_t)s.start; s.step > 0 ? i < (mp_int_t)s.stop : i > (mp_int_t)s.stop; i += s.step) {
        if (at) vstr_add_strn(&v, (const char *)b + at[i], at[i + 1] - at[i]); else vstr_add_byte(&v, b[i]);
    }
    if (at) m_del(uint32_t, at, len + 1);
    if (text) return mp_obj_new_str_from_vstr(&v);
    return mp_obj_is_type(self, &mp_type_bytearray) ? mp_obj_new_bytearray(v.len, v.buf) : mp_obj_new_bytes_from_vstr(&v);
}
static mp_obj_t str_swapcase(mp_obj_t o)
{
    size_t n;
    const char *s = mp_obj_str_get_data(o, &n);
    vstr_t v;
    vstr_init(&v, n);
    for (size_t i = 0; i < n; i++) { const unsigned char c = (unsigned char)s[i], l = c | 32; vstr_add_byte(&v, l >= 'a' && l <= 'z' ? c ^ 32 : c); }
    return same(o, &v);
}
MP_DEFINE_CONST_FUN_OBJ_1(py_str_swapcase_obj, str_swapcase);
static mp_obj_t str_expandtabs(size_t na, const mp_obj_t *a)
{
    size_t n;
    const char *s = mp_obj_str_get_data(a[0], &n);
    const mp_int_t w = na > 1 ? mp_obj_get_int(a[1]) : 8;
    mp_int_t col = 0;
    vstr_t v;
    vstr_init(&v, n + 8);
    for (size_t i = 0; i < n; i++) {
        if (s[i] == '\t') { if (w > 0) for (mp_int_t k = w - col % w; k > 0; k--, col++) vstr_add_byte(&v, ' '); continue; }
        vstr_add_byte(&v, (byte)s[i]);
        if (s[i] == '\n' || s[i] == '\r') col = 0; else if (((byte)s[i] & 0xC0) != 0x80) col++;
    }
    return same(a[0], &v);
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(py_str_expandtabs_obj, 1, 2, str_expandtabs);
static mp_obj_t str_translate(mp_obj_t o, mp_obj_t table)
{
    size_t n;
    const char *s = mp_obj_str_get_data(o, &n);
    if (!mp_obj_is_dict_or_ordereddict(table)) mp_raise_TypeError(MP_ERROR_TEXT("translate() takes what maketrans() gives"));
    vstr_t v;
    vstr_init(&v, n);
    for (const byte *p = (const byte *)s, *end = p + n; p < end;) {
        const byte *q = utf8_next_char(p);
        mp_map_elem_t *e = mp_map_lookup(mp_obj_dict_get_map(table), MP_OBJ_NEW_SMALL_INT(utf8_get_char(p)), MP_MAP_LOOKUP);
        if (!e) vstr_add_strn(&v, (const char *)p, (size_t)(q - p));
        else if (mp_obj_is_int(e->value)) vstr_add_char(&v, (unichar)mp_obj_get_int(e->value));
        else if (e->value != mp_const_none) { size_t k; const char *b = mp_obj_str_get_data(e->value, &k); vstr_add_strn(&v, b, k); }
        p = q;
    }
    return same(o, &v);
}
MP_DEFINE_CONST_FUN_OBJ_2(py_str_translate_obj, str_translate);
static mp_obj_t letter_of(mp_obj_t k) { if (!mp_obj_is_str(k)) return k; size_t n; return MP_OBJ_NEW_SMALL_INT(utf8_get_char((const byte *)mp_obj_str_get_data(k, &n))); }
static mp_obj_t str_maketrans(size_t na, const mp_obj_t *a)
{
    mp_obj_t d = mp_obj_new_dict(0);
    if (na == 1) {
        const mp_map_t *m = mp_obj_dict_get_map(a[0]);
        for (size_t i = 0; i < m->alloc; i++) if (mp_map_slot_is_filled(m, i)) mp_obj_dict_store(d, letter_of(m->table[i].key), m->table[i].value);
        return d;
    }
    size_t n, k, z = 0;
    const byte *x = (const byte *)mp_obj_str_get_data(a[0], &n), *y = (const byte *)mp_obj_str_get_data(a[1], &k), *gone = na > 2 ? (const byte *)mp_obj_str_get_data(a[2], &z) : NULL;
    if (utf8_charlen(x, n) != utf8_charlen(y, k)) mp_raise_ValueError(MP_ERROR_TEXT("the first two maketrans arguments must have equal length"));
    for (const byte *end = x + n; x < end; x = utf8_next_char(x), y = utf8_next_char(y)) mp_obj_dict_store(d, MP_OBJ_NEW_SMALL_INT(utf8_get_char(x)), MP_OBJ_NEW_SMALL_INT(utf8_get_char(y)));
    for (const byte *end = gone + z; gone < end; gone = utf8_next_char(gone)) mp_obj_dict_store(d, MP_OBJ_NEW_SMALL_INT(utf8_get_char(gone)), mp_const_none);
    return d;
}
static MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(str_maketrans_obj, 1, 3, str_maketrans);
MP_DEFINE_CONST_STATICMETHOD_OBJ(py_str_maketrans_obj, MP_ROM_PTR(&str_maketrans_obj));
static mp_obj_t looks(mp_obj_t o, char what)
{
    size_t n;
    const char *s = mp_obj_str_get_data(o, &n);
    bool in = false, any = false;
    for (size_t i = 0; i < n; i++) {
        const unsigned char c = (unsigned char)s[i], l = c | 32;
        const bool letter = l >= 'a' && l <= 'z';
        if (what == 'a' && c >= 0x80) return mp_const_false;
        if (what == 'p' && (c < 32 || c == 127)) return mp_const_false;
        if (what == 'i' && !letter && c != '_' && c < 0x80 && !(i && c >= '0' && c <= '9')) return mp_const_false;
        if (what == 't') { if (letter && (c == l) != in) return mp_const_false; any |= letter; in = letter || c >= 0x80; }
    }
    return mp_obj_new_bool(what == 't' ? any : what == 'i' ? n > 0 : true);
}
static mp_obj_t str_istitle(mp_obj_t o) { return looks(o, 't'); }
MP_DEFINE_CONST_FUN_OBJ_1(py_str_istitle_obj, str_istitle);
static mp_obj_t str_isidentifier(mp_obj_t o) { return looks(o, 'i'); }
MP_DEFINE_CONST_FUN_OBJ_1(py_str_isidentifier_obj, str_isidentifier);
static mp_obj_t str_isprintable(mp_obj_t o) { return looks(o, 'p'); }
MP_DEFINE_CONST_FUN_OBJ_1(py_str_isprintable_obj, str_isprintable);
static mp_obj_t str_isascii(mp_obj_t o) { return looks(o, 'a'); }
MP_DEFINE_CONST_FUN_OBJ_1(py_str_isascii_obj, str_isascii);
static mp_obj_t str_format_map(mp_obj_t o, mp_obj_t d) { return mp_obj_str_format(1, &o, mp_obj_dict_get_map(d)); }
MP_DEFINE_CONST_FUN_OBJ_2(py_str_format_map_obj, str_format_map);

// utf-8 and ascii are MicroPython's; the ones old files are in, here
static char encoding(size_t n, const mp_obj_t *a)
{
    const char *s = n > 1 ? mp_obj_str_get_str(a[1]) : "";
    char b[16];
    size_t k = 0;
    for (; *s && k < sizeof b - 1; s++) if (*s != '-' && *s != '_' && *s != ' ') b[k++] = *s >= 'A' && *s <= 'Z' ? (char)(*s + 32) : *s;
    b[k] = 0;
    if (!strcmp(b, "latin1") || !strcmp(b, "iso88591") || !strcmp(b, "cp1252") || !strcmp(b, "l1")) return 'l';
    if (!strcmp(b, "utf8sig")) return 's';
    if (!strcmp(b, "ascii") || !strcmp(b, "usascii")) return 'a';
    return !k || !strcmp(b, "utf8") ? 'u' : '?';
}
static mp_obj_t bytes_decode(size_t n, const mp_obj_t *a)
{
    const char e = encoding(n, a);
    mp_obj_t v[3] = {a[0], n > 1 ? a[1] : MP_OBJ_NULL, n > 2 ? a[2] : mp_const_none};
    if (e != '?') v[1] = MP_OBJ_NEW_QSTR(e == 'a' ? MP_QSTR_ascii : MP_QSTR_utf_hyphen_8);
    mp_buffer_info_t b;
    mp_get_buffer_raise(a[0], &b, MP_BUFFER_READ);
    if (e == 'l') {
        vstr_t o;
        vstr_init(&o, b.len + 8);
        for (size_t i = 0; i < b.len; i++) vstr_add_char(&o, ((const byte *)b.buf)[i]);
        return mp_obj_new_str_from_utf8_vstr(&o);
    }
    if (e == 's' && b.len >= 3 && !memcmp(b.buf, "\xEF\xBB\xBF", 3)) v[0] = mp_obj_new_bytes((const byte *)b.buf + 3, b.len - 3);
    return mp_obj_str_make_new(&mp_type_str, 3, 0, v);
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(py_bytes_decode_obj, 1, 3, bytes_decode);
static mp_obj_t str_encode(size_t n, const mp_obj_t *a)
{
    const char e = encoding(n, a);
    const qstr how = n > 2 ? mp_obj_str_get_qstr(a[2]) : MP_QSTR_strict;
    if (e == 'l' || (e == 'a' && how != MP_QSTR_strict)) {
        size_t k;
        const byte *s = (const byte *)mp_obj_str_get_data(a[0], &k), *end = s + k;
        vstr_t o;
        vstr_init(&o, k);
        for (; s < end; s = utf8_next_char(s)) {
            const unichar c = utf8_get_char(s);
            if (c < (e == 'l' ? 256u : 128u)) vstr_add_byte(&o, (byte)c);
            else if (how == MP_QSTR_replace) vstr_add_byte(&o, '?');
            else if (how == MP_QSTR_backslashreplace) vstr_printf(&o, c < 256 ? "\\x%02x" : c < 65536 ? "\\u%04x" : "\\U%08x", (unsigned)c);
            else if (how != MP_QSTR_ignore) mp_raise_msg(&py_type_UnicodeEncodeError, MP_ERROR_TEXT("a character isn't in this encoding"));
        }
        return mp_obj_new_bytes_from_vstr(&o);
    }
    mp_obj_t v[2] = {a[0], e == '?' ? a[1] : MP_OBJ_NEW_QSTR(e == 'a' ? MP_QSTR_ascii : MP_QSTR_utf_hyphen_8)};
    return MP_OBJ_TYPE_GET_SLOT(&mp_type_bytes, make_new)(&mp_type_bytes, 2, 0, v);
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(py_str_encode_obj, 1, 3, str_encode);

// ---------------------------------------------------------------- builtins, and arguments by name
static mp_obj_t int_bit_length(mp_obj_t o)
{
    mp_int_t n = 0;
    while (!mp_obj_is_small_int(o)) o = mp_binary_op(MP_BINARY_OP_RSHIFT, o, MP_OBJ_NEW_SMALL_INT(24)), n += 24;
    mp_int_t v = MP_OBJ_SMALL_INT_VALUE(o);
    if (v < 0 && n) v = ~v;   // (what's below was cut towards minus infinity)
    for (mp_uint_t u = (mp_uint_t)(v < 0 ? -v : v); u; u >>= 1) n++;
    return MP_OBJ_NEW_SMALL_INT(n);
}
MP_DEFINE_CONST_FUN_OBJ_1(py_int_bit_length_obj, int_bit_length);
static mp_obj_t float_is_integer(mp_obj_t o) { const mp_float_t v = mp_obj_float_get(o); return mp_obj_new_bool(isfinite(v) && v == floor(v)); }
static MP_DEFINE_CONST_FUN_OBJ_1(float_is_integer_obj, float_is_integer);
static const mp_rom_map_elem_t float_table[] = {{MP_ROM_QSTR(MP_QSTR_is_integer), MP_ROM_PTR(&float_is_integer_obj)}};
MP_DEFINE_CONST_DICT(py_float_dict, float_table);
static mp_obj_t op_contains(mp_obj_t o, mp_obj_t x) { return mp_binary_op(MP_BINARY_OP_CONTAINS, o, x); }
MP_DEFINE_CONST_FUN_OBJ_2(py_op_contains_obj, op_contains);
static mp_obj_t op_len(mp_obj_t o) { return mp_obj_len(o); }
MP_DEFINE_CONST_FUN_OBJ_1(py_op_len_obj, op_len);
static mp_obj_t op_iter(mp_obj_t o) { return mp_getiter(o, NULL); }
MP_DEFINE_CONST_FUN_OBJ_1(py_op_iter_obj, op_iter);
static mp_obj_t b_ascii(mp_obj_t o)
{
    vstr_t v, w;
    mp_print_t p;
    vstr_init_print(&v, 16, &p);
    mp_obj_print_helper(&p, o, PRINT_REPR);
    vstr_init(&w, v.len);
    for (const byte *s = (const byte *)v.buf, *end = s + v.len; s < end; s = utf8_next_char(s)) {
        const unichar c = utf8_get_char(s);
        if (c < 128) vstr_add_byte(&w, (byte)c); else vstr_printf(&w, c < 256 ? "\\x%02x" : c < 65536 ? "\\u%04x" : "\\U%08x", (unsigned)c);
    }
    return mp_obj_new_str_from_vstr(&w);
}
MP_DEFINE_CONST_FUN_OBJ_1(py_ascii_obj, b_ascii);
static mp_obj_t b_format(size_t n, const mp_obj_t *a)
{
    vstr_t v;
    vstr_init(&v, 16);
    vstr_add_str(&v, "{:");
    if (n > 1) vstr_add_str(&v, mp_obj_str_get_str(a[1]));
    vstr_add_byte(&v, '}');
    mp_obj_t x[2] = {mp_obj_new_str_from_vstr(&v), a[0]};
    return mp_obj_str_format(2, x, NULL);
}
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(py_format_obj, 1, 2, b_format);
static mp_obj_t b_vars(size_t n, const mp_obj_t *a) { return n ? mp_load_attr(a[0], MP_QSTR___dict__) : MP_OBJ_FROM_PTR(mp_locals_get()); }
MP_DEFINE_CONST_FUN_OBJ_VAR_BETWEEN(py_vars_obj, 0, 1, b_vars);

extern const mp_obj_fun_builtin_var_t int_from_bytes_fun_obj, str_split_obj, str_rsplit_obj;
size_t py_named(void *f, size_t n, size_t n_kw, void *const *args, void **out)
{
    static const struct { const void *f; uint16_t name[3]; mp_rom_obj_t dflt[3]; } T[] = {
        {&py_bytes_decode_obj, {0, MP_QSTR_encoding, MP_QSTR_errors}, {MP_ROM_NONE, MP_ROM_QSTR(MP_QSTR_utf_hyphen_8), MP_ROM_NONE}},
        {&py_str_encode_obj, {0, MP_QSTR_encoding, MP_QSTR_errors}, {MP_ROM_NONE, MP_ROM_QSTR(MP_QSTR_utf_hyphen_8), MP_ROM_NONE}},
        {&str_split_obj, {0, MP_QSTR_sep, MP_QSTR_maxsplit}, {MP_ROM_NONE, MP_ROM_NONE, MP_ROM_INT(-1)}},
        {&str_rsplit_obj, {0, MP_QSTR_sep, MP_QSTR_maxsplit}, {MP_ROM_NONE, MP_ROM_NONE, MP_ROM_INT(-1)}},
        {&py_str_expandtabs_obj, {0, MP_QSTR_tabsize, 0}, {MP_ROM_NONE, MP_ROM_INT(8), MP_ROM_NONE}},
        {&mp_builtin_sum_obj, {0, MP_QSTR_start, 0}, {MP_ROM_NONE, MP_ROM_INT(0), MP_ROM_NONE}},
        {&mp_builtin_round_obj, {0, MP_QSTR_ndigits, 0}, {MP_ROM_NONE, MP_ROM_NONE, MP_ROM_NONE}},
        {&mp_builtin_pow_obj, {MP_QSTR_base, MP_QSTR_exp, MP_QSTR_mod}, {MP_ROM_NONE, MP_ROM_NONE, MP_ROM_NONE}},
        {&int_from_bytes_fun_obj, {0, MP_QSTR_bytes, MP_QSTR_byteorder}, {MP_ROM_NONE, MP_ROM_NONE, MP_ROM_QSTR(MP_QSTR_big)}},
    };
    for (size_t t = 0; t < MP_ARRAY_SIZE(T); t++) {
        if (T[t].f != f || n > 3) continue;
        uint32_t has = (1u << n) - 1;
        for (size_t i = 0; i < 3; i++) out[i] = i < n ? args[i] : (void *)T[t].dflt[i];
        for (size_t k = 0; k < n_kw; k++) {
            size_t i = 0;
            while (i < 3 && !(T[t].name[i] && args[n + 2 * k] == MP_OBJ_NEW_QSTR(T[t].name[i]))) i++;
            if (i == 3 || has >> i & 1) goto wrong;
            out[i] = args[n + 2 * k + 1], has |= 1u << i;
        }
        return has & 4 ? 3 : has & 2 ? 2 : 1;
    }
wrong:
    mp_raise_TypeError(MP_ERROR_TEXT("function doesn't take these keyword arguments"));
}

// ---------------------------------------------------------------- from the first line to the last
static const char *said(mp_obj_t e, vstr_t *v)   // an error's text
{
    mp_print_t p;
    vstr_init_print(v, 64, &p);
    mp_obj_print_helper(&p, e, PRINT_STR);
    return vstr_null_terminated_str(v);
}
void py_hint(void *e)   // at the prompt, under an error
{
    vstr_t v;
    const char *s = py_explain(mp_obj_get_type_str(MP_OBJ_FROM_PTR(e)), said(MP_OBJ_FROM_PTR(e), &v));
    if (!s) return;
    const int cols = py_ids(5);
    int x = 0;
    mp_print_str(&mp_plat_print, "\x1b[2m");
    while (*s) {   // wrapped at the words
        const int n = (int)strcspn(s, " ");
        if (x && x + 1 + n >= cols) mp_print_str(&mp_plat_print, "\n"), x = 0;
        mp_printf(&mp_plat_print, "%s%.*s", x ? " " : "", n, s);
        x += n + !!x, s += n + (s[n] == ' ');
    }
    mp_print_str(&mp_plat_print, "\x1b[0m\n");
}
static void report(mp_obj_t e, const char *script)   // for the Editor: where in the script it was, or else where it was
{
    size_t n, *at, k = 0;
    mp_obj_exception_get_traceback(e, &n, &at);
    while (k < n && strcmp(qstr_str((qstr)at[k]), script)) k += 3;   // from the innermost out
    if (k >= n) k = 0;
    vstr_t v;
    const char *text = said(e, &v);
    py_trouble(n ? qstr_str((qstr)at[k]) : script, n ? (int)at[k + 1] : 0, mp_obj_get_type_str(e), text);
}
static int ended(nlr_buf_t *nlr, const char *script)   // how it ended, said on stderr if it must be
{
    if (!nlr->ret_val) return 143;   // put an end to: the kernel says by which signal
    mp_obj_t e = MP_OBJ_FROM_PTR(nlr->ret_val);
    mp_obj_t t = MP_OBJ_FROM_PTR(mp_obj_get_type(e));
    if (mp_obj_is_subclass_fast(t, MP_OBJ_FROM_PTR(&mp_type_SystemExit))) {
        mp_obj_t v = mp_obj_exception_get_value(e);
        if (v == mp_const_none) return 0;
        if (mp_obj_is_int(v)) return mp_obj_get_int_truncated(v) & 255;
        mp_obj_print_helper(&py_stderr_print, v, PRINT_STR);
        mp_print_str(&py_stderr_print, "\n");
        return 1;
    }
    mp_obj_print_exception(&py_stderr_print, e);
    if (mp_obj_is_subclass_fast(t, MP_OBJ_FROM_PTR(&mp_type_KeyboardInterrupt))) return 130;
    if (script) report(e, script);
    return 1;
}
static void add_path(const char *s) { mp_obj_list_append(mp_sys_path, mp_obj_new_str_via_qstr(s, strlen(s))); }
static __attribute__((noinline)) int go(const struct py_job *j)
{
    nlr_buf_t nlr;
    nlr_set_abort(&nlr);
    int ret = 0;
    if (nlr_push(&nlr) == 0) {
        mp_sys_path = mp_obj_new_list(0, NULL);
        add_path(j->dir);
        add_path(".frozen");
        char home[256];
        const int hn = py_text('e', "HOME", home, sizeof home - 8);
        if (hn > 0) { memcpy(home + hn, "/python", 8); add_path(home); }
        mp_obj_list_init(MP_OBJ_TO_PTR(mp_sys_argv), 0);
        for (int i = 0; i < j->argc; i++) mp_obj_list_append(mp_sys_argv, mp_obj_new_str(j->argv[i], strlen(j->argv[i])));
        if (j->how == 'r') {
            ret = pyexec_friendly_repl() & 255;
        } else if (j->how == 'm') {
            mp_obj_t a[5] = {mp_obj_new_str_via_qstr(j->src, strlen(j->src)), mp_const_none, mp_const_none, mp_const_false, MP_OBJ_NEW_SMALL_INT(0)};
            mp_store_global(MP_QSTR___name__, MP_OBJ_NEW_QSTR(MP_QSTR___main__));
            mp_builtin___import__(5, a);   // `level` false: it runs as __main__
        } else {
            mp_lexer_t *lex = j->how == 'f' ? mp_lexer_new_from_file(qstr_from_str(j->src))
                : j->how == 'c' ? mp_lexer_new_from_str_len(MP_QSTR__lt_string_gt_, j->src, strlen(j->src), 0) : lexer_of(NULL, 0, MP_QSTR__lt_stdin_gt_);
            const qstr name = lex->source_name;
            if (j->how == 'f') mp_store_global(MP_QSTR___file__, MP_OBJ_NEW_QSTR(name));
            mp_parse_tree_t t = mp_parse(lex, MP_PARSE_FILE_INPUT);
            mp_obj_t f = mp_compile(&t, name, false);
            mp_call_function_0(f);
        }
        mp_handle_pending(MP_HANDLE_PENDING_CALLBACKS_AND_EXCEPTIONS);
        nlr_pop();
    } else {
        py_raw(0);
        nlr_buf_t again;   // telling it may fail too: no memory, or an object that can't be printed
        nlr_set_abort(&again);
        if (nlr_push(&again) == 0) { ret = ended(&nlr, j->how == 'f' ? j->src : NULL); nlr_pop(); } else ret = 1;
    }
    nlr_set_abort(NULL);
    return ret;
}
static __attribute__((noinline)) void finish(void)   // atexit's, and every file still open
{
    nlr_buf_t nlr;
    if (nlr_push(&nlr) == 0) {
        if (MP_STATE_PORT(py_atexit) != MP_OBJ_NULL) { mp_obj_t f = MP_STATE_PORT(py_atexit); MP_STATE_PORT(py_atexit) = MP_OBJ_NULL; mp_call_function_0(f); }
        nlr_pop();
    } else if (nlr.ret_val) { nlr_buf_t b; if (nlr_push(&b) == 0) { mp_obj_print_exception(&py_stderr_print, MP_OBJ_FROM_PTR(nlr.ret_val)); nlr_pop(); } }
    gc_sweep_all();
}
MP_REGISTER_ROOT_POINTER(mp_obj_t py_atexit);

int py_main(const struct py_job *j, void *top, size_t stack)
{
    mp_state_ctx_t *st = calloc(1, sizeof *st);
    const size_t first = 192 * 1024;
    void *heap = st ? py_heap(first) : NULL;
    if (!heap) { free(st); return -ENOMEM; }
    py_state = st;
    mp_cstack_init_with_top(top, stack);
    gc_init(heap, (char *)heap + first);
    mp_init();
    const int r = go(j);
    finish();
    mp_deinit();
    pyf_flush(NULL, 1);
    py_state = NULL;
    free(st);
    return r;
}
static mp_obj_t t_atexit(mp_obj_t f) { MP_STATE_PORT(py_atexit) = f; return mp_const_none; }
MP_DEFINE_CONST_FUN_OBJ_1(py_atexit_obj, t_atexit);
