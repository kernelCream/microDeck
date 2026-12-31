// What the patched MicroPython sources use from modtandem.c.
#pragma once
#include <stddef.h>
#include <stdint.h>
struct _mp_obj_type_t; struct _mp_obj_fun_builtin_fixed_t; struct _mp_obj_fun_builtin_var_t; struct _mp_print_t; struct _mp_rom_obj_static_class_method_t; struct _mp_obj_dict_t;
extern const struct _mp_obj_dict_t py_float_dict;
void *py_heap(size_t n);
void py_heap_free(void *p);
void py_look(void);
void py_wfe(int ms);
uint32_t py_seed(void);
__attribute__((noreturn)) void py_raise_os(int err, const char *what);
extern const char py_help_text[];
void py_hint(void *exception);
extern const struct _mp_print_t py_stderr_print;
extern const struct _mp_obj_type_t py_type_FileNotFoundError, py_type_FileExistsError, py_type_PermissionError, py_type_IsADirectoryError,
    py_type_NotADirectoryError, py_type_TimeoutError, py_type_ConnectionError, py_type_ConnectionRefusedError, py_type_ConnectionResetError, py_type_BrokenPipeError,
    py_type_BlockingIOError, py_type_ChildProcessError, py_type_InterruptedError, py_type_ProcessLookupError, py_type_ModuleNotFoundError, py_type_RecursionError,
    py_type_UnboundLocalError, py_type_UnicodeDecodeError, py_type_UnicodeEncodeError, py_type_Warning, py_type_UserWarning, py_type_DeprecationWarning,
    py_type_RuntimeWarning, py_type_FutureWarning;
void *py_step_slice(void *self, const uint8_t *b, size_t n, void *slice);   // a string's, or bytes': s[::-1]
void *py_case(const char *s, size_t n, int up);
size_t py_named(void *f, size_t n, size_t n_kw, void *const *args, void **out);   // arguments given by name to what takes none: in their places
extern const struct _mp_obj_fun_builtin_var_t py_str_ljust_obj, py_str_rjust_obj, py_str_center_obj, py_str_encode_obj, py_bytes_decode_obj, py_str_expandtabs_obj, py_format_obj, py_vars_obj;
extern const struct _mp_obj_fun_builtin_fixed_t py_str_zfill_obj, py_str_title_obj, py_str_capitalize_obj, py_str_isalnum_obj, py_str_removeprefix_obj, py_str_removesuffix_obj, py_str_swapcase_obj, py_str_translate_obj, py_str_istitle_obj, py_str_isidentifier_obj,
    py_str_isprintable_obj, py_str_isascii_obj, py_str_format_map_obj, py_ascii_obj, py_op_contains_obj, py_op_len_obj, py_op_iter_obj, py_int_bit_length_obj;
extern const struct _mp_rom_obj_static_class_method_t py_str_maketrans_obj;
