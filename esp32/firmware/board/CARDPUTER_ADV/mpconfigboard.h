#define MICROPY_HW_BOARD_NAME               "M5Stack Cardputer ADV (SnakeByte)"
#define MICROPY_HW_MCU_NAME                 "ESP32-S3"

// One fixed Python heap, allocated at boot. With the stock auto-growing heap MicroPython grabs
// the largest free block of system RAM whenever it runs short, and on a board without PSRAM
// that starves Wi-Fi ("WiFi Out of Memory") and can hang the USB stack. SnakeByte's code is
// frozen into flash, so 160 KB is plenty and the rest of RAM stays free for Wi-Fi.
#define MICROPY_GC_INITIAL_HEAP_SIZE        (160 * 1024)
#define MICROPY_GC_SPLIT_HEAP_AUTO          (0)
// main.c allocates the heap with this; py/mpconfig.h only defines it when auto-growth is on.
#define MP_PLAT_ALLOC_HEAP(size)            malloc(size)

// Not used by SnakeByte: saves flash and RAM.
#define MICROPY_PY_BLUETOOTH                (0)

// The REPL runs over native USB. UART0's default pins (43/44) are the speaker's I2S word
// clock and the IR LED on the Cardputer, so no UART REPL.
#define MICROPY_HW_ENABLE_UART_REPL         (0)

#define MICROPY_HW_I2C0_SCL                 (9)
#define MICROPY_HW_I2C0_SDA                 (8)
