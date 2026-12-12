#include "sound.h"
#include "board.h"
#include "driver/ledc.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"

namespace sound {
namespace {

// the backlight uses LEDC channel 0 / timer 0
constexpr ledc_timer_t TIMER = LEDC_TIMER_2;
constexpr ledc_channel_t CH = LEDC_CHANNEL_4;
struct Tone { int hz; int ms; float vol; };
QueueHandle_t s_q;
bool s_on = true;

void task(void *)
{
    Tone t;
    for (;;) {
        if (xQueueReceive(s_q, &t, portMAX_DELAY) != pdTRUE) continue;
        ledc_set_freq(LEDC_LOW_SPEED_MODE, TIMER, t.hz);
        ledc_set_duty(LEDC_LOW_SPEED_MODE, CH, (uint32_t)(t.vol * 256));   // up to a 25% duty: loud enough
        ledc_update_duty(LEDC_LOW_SPEED_MODE, CH);
        vTaskDelay(pdMS_TO_TICKS(t.ms));
        ledc_set_duty(LEDC_LOW_SPEED_MODE, CH, 0);
        ledc_update_duty(LEDC_LOW_SPEED_MODE, CH);
    }
}

}  // namespace

void init()
{
    ledc_timer_config_t tc = {};
    tc.speed_mode = LEDC_LOW_SPEED_MODE;
    tc.duty_resolution = LEDC_TIMER_10_BIT;
    tc.timer_num = TIMER;
    tc.freq_hz = 1000;
    tc.clk_cfg = LEDC_AUTO_CLK;
    ledc_timer_config(&tc);
    ledc_channel_config_t cc = {};
    cc.gpio_num = PIN_SPK;
    cc.speed_mode = LEDC_LOW_SPEED_MODE;
    cc.channel = CH;
    cc.timer_sel = TIMER;
    cc.duty = 0;
    ledc_channel_config(&cc);
    s_q = xQueueCreate(8, sizeof(Tone));
    xTaskCreate(task, "sound", 2048, nullptr, 10, nullptr);
}

void set_on(bool on) { s_on = on; }

void beep(int hz, float seconds, float vol)
{
    if (!s_on || !s_q) return;
    Tone t = {hz, (int)(seconds * 1000), vol < 0 ? 0 : vol > 1 ? 1 : vol};
    xQueueSend(s_q, &t, 0);
}

}  // namespace sound
