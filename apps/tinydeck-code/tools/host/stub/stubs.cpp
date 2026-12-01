// The ESP32 parts the Lua runtime touches, for running programs on the PC.
#include "freertos/FreeRTOS.h"
#include "esp_timer.h"
#include "esp_random.h"
#include "kbd.h"
#include "audio.h"
#include "lcd.h"
#include <stdlib.h>
#include <time.h>
static int64_t s_now;   // simulated time: each frame wait moves it on
int g_frames, g_frame_limit = 90;
namespace luart { void stop(); }
SemaphoreHandle_t xSemaphoreCreateMutex() { return (void *)1; }
int xSemaphoreTake(SemaphoreHandle_t, TickType_t) { return 1; }
int xSemaphoreGive(SemaphoreHandle_t) { return 1; }
QueueHandle_t xQueueCreate(int, int) { return (void *)1; }
int xQueueSend(QueueHandle_t, const void *, TickType_t) { return 1; }
int xQueueReceive(QueueHandle_t, void *, TickType_t) { return 0; }
int xTaskCreatePinnedToCore(void (*)(void *), const char *, int, void *, int, TaskHandle_t *, int) { return 1; }
void vTaskDelay(TickType_t t) { s_now += t * 1000; }
void vTaskDelayUntil(TickType_t *, TickType_t t) { s_now += t * 1000; if (++g_frames >= g_frame_limit) luart::stop(); }
TickType_t xTaskGetTickCount() { return (TickType_t)(s_now / 1000); }
int64_t esp_timer_get_time() { return s_now += 50; }
uint32_t esp_random() { return (uint32_t)rand() * 2654435761u; }
uint64_t g_held;
namespace kbd {
uint64_t held() { return g_held; }
}
namespace audio {
bool init(int) { return true; }
int64_t write(int16_t *, size_t, bool) { return 0; }
void set_volume(int) {}
int volume() { return 5; }
}
namespace lcd { void push(const uint16_t *, int, int) {} void init() {} void brightness(int) {} }
