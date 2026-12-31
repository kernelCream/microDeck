#pragma once
#include "py/obj.h"
#include "bridge.h"
#define CHAR_CTRL_C (3)
#define mp_hal_ticks_ms() ((mp_uint_t)py_ms())
#define mp_hal_ticks_us() ((mp_uint_t)py_us())
#define mp_hal_ticks_cpu() ((mp_uint_t)py_us())
#define mp_hal_time_ns() (py_us() * 1000)
void mp_hal_delay_ms(mp_uint_t ms);
void mp_hal_delay_us(mp_uint_t us);
void mp_hal_set_interrupt_char(int c);
int mp_hal_stdin_rx_chr(void);
mp_uint_t mp_hal_stdout_tx_strn(const char *s, size_t n);
void mp_hal_stdout_tx_strn_cooked(const char *s, size_t n);
void mp_hal_stdout_tx_str(const char *s);
int mp_hal_readline(vstr_t *v, const char *prompt);
#define mp_hal_readline mp_hal_readline   // input() asks whether there is one
#define MICROPY_HAL_HAS_STDIO_MODE_SWITCH (1)
void mp_hal_stdio_mode_raw(void);
void mp_hal_stdio_mode_orig(void);
