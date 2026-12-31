// MicroPython as Tandem has it: what CPython scripts expect, within reason. tools/mkpython.sh reads this too, so run
// it after a change here.
#include <stdint.h>
#include <alloca.h>
#include <limits.h>
#ifndef SSIZE_MAX
#define SSIZE_MAX INT32_MAX   // (the board's limits.h has none)
#endif
typedef long mp_off_t;

#define MICROPY_CONFIG_ROM_LEVEL            (MICROPY_CONFIG_ROM_LEVEL_EXTRA_FEATURES)
#define MICROPY_MPHALPORT_H                 "mphal_tandem.h"
#define mp_hal_pin_obj_t
#define MP_STATE_PORT                       MP_STATE_VM

// ---- memory: it begins small, and grows as the script does
#define MICROPY_ENABLE_COMPILER             (1)
#define MICROPY_ENABLE_GC                   (1)
#define MICROPY_ENABLE_FINALISER            (1)
#define MICROPY_GC_SPLIT_HEAP               (1)
#define MICROPY_GC_SPLIT_HEAP_AUTO          (1)
#define MP_PLAT_ALLOC_HEAP(n)               py_heap(n)
#define MP_PLAT_FREE_HEAP(p)                py_heap_free(p)
#define MICROPY_STACK_CHECK                 (1)
#define MICROPY_ALLOC_PATH_MAX              (256)
#if defined(__XTENSA__)
#define MICROPY_NLR_SETJMP                  (1)
#endif

// ---- the language
#define MICROPY_LONGINT_IMPL                (MICROPY_LONGINT_IMPL_MPZ)
#define MICROPY_FLOAT_IMPL                  (MICROPY_FLOAT_IMPL_DOUBLE)   // the same digits as on a PC
#define MICROPY_ENABLE_SOURCE_LINE          (1)
#define MICROPY_ERROR_REPORTING             (MICROPY_ERROR_REPORTING_DETAILED)
#define MICROPY_WARNINGS                    (0)
#define MPZ_DIG_SIZE                        (16)     // the library is made for that
#define MICROPY_PY_DELATTR_SETATTR          (1)
#define MICROPY_PY_ALL_INPLACE_SPECIAL_METHODS (1)
#define MICROPY_PY_REVERSE_SPECIAL_METHODS  (1)
#define MICROPY_PY_BUILTINS_RANGE_BINOP     (1)
#define MICROPY_PY_BUILTINS_NEXT2           (1)
#define MICROPY_PY_BUILTINS_COMPILE         (1)
#define MICROPY_PY_BUILTINS_HELP            (1)
#define MICROPY_PY_BUILTINS_HELP_TEXT       py_help_text
#define MICROPY_PY_BUILTINS_HELP_MODULES    (1)
#define MICROPY_PY_COLLECTIONS_NAMEDTUPLE__ASDICT (1)
#define MICROPY_PY_MATH_ISCLOSE             (1)
#define MICROPY_PY_MATH_FACTORIAL           (1)
#define MICROPY_PY_MATH_SPECIAL_FUNCTIONS   (1)
#define MICROPY_PY_STRUCT_UNSAFE_TYPECODES  (0)
#define MICROPY_PY_SYS_PLATFORM             "tandem"
#define MICROPY_PY_SYS_PATH_ARGV_DEFAULTS   (0)
#define MICROPY_PY_SYS_EXC_INFO             (1)
#define MICROPY_PY_SYS_GETSIZEOF            (1)
#define MICROPY_PY_SYS_TRACEBACKLIMIT       (1)
#define MICROPY_PY_SYS_STDFILES             (1)
#define MICROPY_PY_SYS_STDIO_BUFFER         (1)
#define MICROPY_MODULE___FILE__             (1)
#define MICROPY_MODULE_GETATTR              (1)
#define MICROPY_MODULE_OVERRIDE_MAIN_IMPORT (1)
#define MICROPY_KBD_EXCEPTION               (1)
#define MICROPY_ENABLE_VM_ABORT             (1)
#define MICROPY_PYEXEC_ENABLE_VM_ABORT      (1)
#define MICROPY_PYEXEC_ENABLE_EXIT_CODE_HANDLING (1)
#define MICROPY_ERROR_PRINTER               (&py_stderr_print)

// ---- the library is built in, as bytecode (third_party/micropython/frozen_content.c)
#ifndef MICROPY_MODULE_FROZEN_MPY
#define MICROPY_MODULE_FROZEN_MPY           (1)
#define MICROPY_MODULE_FROZEN_STR           (1)
#define MICROPY_QSTR_EXTRA_POOL             mp_qstr_frozen_const_pool
#endif

// ---- the prompt
#define MICROPY_HELPER_REPL                 (1)
#define MICROPY_REPL_AUTO_INDENT            (1)
#define MICROPY_REPL_EMACS_KEYS             (1)
#define MICROPY_READLINE_HISTORY_SIZE       (50)
#define MICROPY_REPL_INFO                   (0)
#define MICROPY_BANNER_MACHINE              "Tandem"
#define MICROPY_HW_BOARD_NAME               "microDeck"
#define MICROPY_HW_MCU_NAME                 "ESP32-S3"

// ---- modules: files, time, the network and programs are Tandem's own (modtandem.c, lib/)
#define MICROPY_VFS                         (0)
#define MICROPY_READER_VFS                  (0)
#define MICROPY_PY_IO_FILEIO                (0)
#define MICROPY_PY_THREAD                   (0)
#define MICROPY_PY_MACHINE                  (0)
#define MICROPY_PY_OS                       (0)
#define MICROPY_PY_TIME                     (0)
#define MICROPY_PY_HASHLIB                  (0)
#define MICROPY_PY_RE                       (0)     // pyre.cpp and lib/re.py: all that CPython's has, nearly
#define MICROPY_PY_SYS_EXECUTABLE           (1)
#define MICROPY_PY_CRYPTOLIB                (0)
#define MICROPY_PY_SSL                      (0)
#define MICROPY_PY_FRAMEBUF                 (1)     // a script draws in one, then deck.picture() shows it
#define MICROPY_PY_PLATFORM                 (0)
#define MICROPY_PY_NETWORK                  (0)
#define MICROPY_PY_SOCKET                   (0)
#define MICROPY_PY_WEBSOCKET                (0)
#define MICROPY_PY_ONEWIRE                  (0)
#define MICROPY_PY_VFS                      (0)
#define MICROPY_PY_UCTYPES                  (0)
#define MICROPY_PY_WEAKREF                  (0)
#define MICROPY_PY_BINASCII_CRC32           (1)
#define MICROPY_PY_DEFLATE_COMPRESS         (1)
#define MICROPY_PY_SELECT_POSIX_OPTIMISATIONS (0)
#define MICROPY_PY_RANDOM_SEED_INIT_FUNC    (py_seed())
#define MICROPY_EPOCH_IS_1970               (1)

// ---- while it runs: now and then it looks whether Ctrl C was pressed, or something ended it
#define MICROPY_VM_HOOK_COUNT               (400)
#define MICROPY_VM_HOOK_INIT                static unsigned int vm_hook_left = MICROPY_VM_HOOK_COUNT;   // (shared by all that run: it only spaces the looks)
#define MICROPY_VM_HOOK_POLL                if (--vm_hook_left > MICROPY_VM_HOOK_COUNT || !vm_hook_left) { vm_hook_left = MICROPY_VM_HOOK_COUNT; py_look(); }
#define MICROPY_VM_HOOK_LOOP                MICROPY_VM_HOOK_POLL
#define MICROPY_VM_HOOK_RETURN              MICROPY_VM_HOOK_POLL
#define MICROPY_INTERNAL_WFE(ms)            py_wfe(ms)
#define MICROPY_BEGIN_ATOMIC_SECTION()      (0)
#define MICROPY_END_ATOMIC_SECTION(x)       (void)(x)

// ---- what a script finds without importing
#define MICROPY_PORT_BUILTINS \
    { MP_ROM_QSTR(MP_QSTR_exit), MP_ROM_PTR(&mp_sys_exit_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_quit), MP_ROM_PTR(&mp_sys_exit_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_IOError), MP_ROM_PTR(&mp_type_OSError) }, \
    { MP_ROM_QSTR(MP_QSTR_FileNotFoundError), MP_ROM_PTR(&py_type_FileNotFoundError) }, \
    { MP_ROM_QSTR(MP_QSTR_FileExistsError), MP_ROM_PTR(&py_type_FileExistsError) }, \
    { MP_ROM_QSTR(MP_QSTR_PermissionError), MP_ROM_PTR(&py_type_PermissionError) }, \
    { MP_ROM_QSTR(MP_QSTR_IsADirectoryError), MP_ROM_PTR(&py_type_IsADirectoryError) }, \
    { MP_ROM_QSTR(MP_QSTR_NotADirectoryError), MP_ROM_PTR(&py_type_NotADirectoryError) }, \
    { MP_ROM_QSTR(MP_QSTR_TimeoutError), MP_ROM_PTR(&py_type_TimeoutError) }, \
    { MP_ROM_QSTR(MP_QSTR_ConnectionError), MP_ROM_PTR(&py_type_ConnectionError) }, \
    { MP_ROM_QSTR(MP_QSTR_ConnectionRefusedError), MP_ROM_PTR(&py_type_ConnectionRefusedError) }, \
    { MP_ROM_QSTR(MP_QSTR_ConnectionResetError), MP_ROM_PTR(&py_type_ConnectionResetError) }, \
    { MP_ROM_QSTR(MP_QSTR_BrokenPipeError), MP_ROM_PTR(&py_type_BrokenPipeError) }, \
    { MP_ROM_QSTR(MP_QSTR_EnvironmentError), MP_ROM_PTR(&mp_type_OSError) }, \
    { MP_ROM_QSTR(MP_QSTR_BlockingIOError), MP_ROM_PTR(&py_type_BlockingIOError) }, \
    { MP_ROM_QSTR(MP_QSTR_ChildProcessError), MP_ROM_PTR(&py_type_ChildProcessError) }, \
    { MP_ROM_QSTR(MP_QSTR_InterruptedError), MP_ROM_PTR(&py_type_InterruptedError) }, \
    { MP_ROM_QSTR(MP_QSTR_ProcessLookupError), MP_ROM_PTR(&py_type_ProcessLookupError) }, \
    { MP_ROM_QSTR(MP_QSTR_ModuleNotFoundError), MP_ROM_PTR(&py_type_ModuleNotFoundError) }, \
    { MP_ROM_QSTR(MP_QSTR_RecursionError), MP_ROM_PTR(&py_type_RecursionError) }, \
    { MP_ROM_QSTR(MP_QSTR_UnboundLocalError), MP_ROM_PTR(&py_type_UnboundLocalError) }, \
    { MP_ROM_QSTR(MP_QSTR_UnicodeDecodeError), MP_ROM_PTR(&py_type_UnicodeDecodeError) }, \
    { MP_ROM_QSTR(MP_QSTR_UnicodeEncodeError), MP_ROM_PTR(&py_type_UnicodeEncodeError) }, \
    { MP_ROM_QSTR(MP_QSTR_Warning), MP_ROM_PTR(&py_type_Warning) }, \
    { MP_ROM_QSTR(MP_QSTR_UserWarning), MP_ROM_PTR(&py_type_UserWarning) }, \
    { MP_ROM_QSTR(MP_QSTR_DeprecationWarning), MP_ROM_PTR(&py_type_DeprecationWarning) }, \
    { MP_ROM_QSTR(MP_QSTR_RuntimeWarning), MP_ROM_PTR(&py_type_RuntimeWarning) }, \
    { MP_ROM_QSTR(MP_QSTR_FutureWarning), MP_ROM_PTR(&py_type_FutureWarning) }, \
    { MP_ROM_QSTR(MP_QSTR_ascii), MP_ROM_PTR(&py_ascii_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_format), MP_ROM_PTR(&py_format_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_vars), MP_ROM_PTR(&py_vars_obj) }, \
    { MP_ROM_QSTR(MP_QSTR___annotations__), MP_ROM_PTR(&mp_const_empty_tuple_obj) },   /* what a class's own begins from */
#define MICROPY_PORT_STR_METHODS \
    { MP_ROM_QSTR(MP_QSTR_ljust), MP_ROM_PTR(&py_str_ljust_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_rjust), MP_ROM_PTR(&py_str_rjust_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_zfill), MP_ROM_PTR(&py_str_zfill_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_title), MP_ROM_PTR(&py_str_title_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_capitalize), MP_ROM_PTR(&py_str_capitalize_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_isalnum), MP_ROM_PTR(&py_str_isalnum_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_removeprefix), MP_ROM_PTR(&py_str_removeprefix_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_removesuffix), MP_ROM_PTR(&py_str_removesuffix_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_swapcase), MP_ROM_PTR(&py_str_swapcase_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_expandtabs), MP_ROM_PTR(&py_str_expandtabs_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_translate), MP_ROM_PTR(&py_str_translate_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_maketrans), MP_ROM_PTR(&py_str_maketrans_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_istitle), MP_ROM_PTR(&py_str_istitle_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_isidentifier), MP_ROM_PTR(&py_str_isidentifier_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_isprintable), MP_ROM_PTR(&py_str_isprintable_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_isascii), MP_ROM_PTR(&py_str_isascii_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_format_map), MP_ROM_PTR(&py_str_format_map_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_casefold), MP_ROM_PTR(&str_lower_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_isdecimal), MP_ROM_PTR(&str_isdigit_obj) }, \
    { MP_ROM_QSTR(MP_QSTR_isnumeric), MP_ROM_PTR(&str_isdigit_obj) },

#include "py_tandem.h"
