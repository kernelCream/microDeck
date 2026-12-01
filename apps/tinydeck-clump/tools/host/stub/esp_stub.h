#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_ERR_NVS_NO_FREE_PAGES 1
#define ESP_ERR_NVS_NEW_VERSION_FOUND 2
typedef int TickType_t;
typedef void *SemaphoreHandle_t;
typedef void *TaskHandle_t;
typedef uint32_t nvs_handle_t;
typedef int uart_port_t;
#define UART_NUM_1 1
#define pdMS_TO_TICKS(x) (x)
#define portMAX_DELAY 0
#define NVS_READONLY 0
#define NVS_READWRITE 1
#define MALLOC_CAP_DMA 1
#define MALLOC_CAP_INTERNAL 2
#define ESP_LOGI(...) do {} while (0)
#define ESP_LOGW(...) do {} while (0)
#define UART_DATA_8_BITS 0
#define UART_PARITY_DISABLE 0
#define UART_STOP_BITS_1 0
#define UART_HW_FLOWCTRL_DISABLE 0
#define UART_SCLK_DEFAULT 0
#define UART_PIN_NO_CHANGE -1
#define GPIO_PULLUP_ONLY 0
typedef int gpio_num_t;
struct uart_config_t { int baud_rate, data_bits, parity, stop_bits, flow_ctrl, source_clk; };
static inline int64_t esp_timer_get_time() { return 0; }
static inline void *heap_caps_malloc(size_t n, int) { return malloc(n); }
static inline size_t heap_caps_get_free_size(int) { return 0; }
static inline SemaphoreHandle_t xSemaphoreCreateMutex() { return (void *)1; }
static inline int xSemaphoreTake(SemaphoreHandle_t, int) { return 1; }
static inline int xSemaphoreGive(SemaphoreHandle_t) { return 1; }
static inline void vTaskDelay(int) {}
static inline void vTaskDelayUntil(TickType_t *, int) {}
static inline TickType_t xTaskGetTickCount() { return 0; }
static inline int xTaskCreatePinnedToCore(void (*)(void *), const char *, int, void *, int, void *, int) { return 1; }
static inline int uart_write_bytes(int, const void *, size_t n) { return (int)n; }
static inline int uart_read_bytes(int, void *, size_t, int) { return 0; }
static inline int uart_driver_install(int, int, int, int, void *, int) { return 0; }
static inline int uart_param_config(int, const uart_config_t *) { return 0; }
static inline int uart_set_pin(int, int, int, int, int) { return 0; }
static inline int gpio_set_pull_mode(gpio_num_t, int) { return 0; }
static inline esp_err_t nvs_flash_init() { return 0; }
static inline esp_err_t nvs_flash_erase() { return 0; }
static inline esp_err_t nvs_open(const char *, int, nvs_handle_t *) { return -1; }
static inline esp_err_t nvs_get_blob(nvs_handle_t, const char *, void *, size_t *) { return -1; }
static inline esp_err_t nvs_set_blob(nvs_handle_t, const char *, const void *, size_t) { return 0; }
static inline esp_err_t nvs_commit(nvs_handle_t) { return 0; }
static inline void nvs_close(nvs_handle_t) {}
static inline void esp_ota_mark_app_valid_cancel_rollback() {}
static inline void tdk_return_start() {}
