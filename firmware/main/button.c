#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_timer.h"

#include "button.h"
#include "config.h"

static btn_cb_t s_cb;
static int s_last_reading = 1;
static int s_stable = 1;
static uint32_t s_debounce_ms = 0;
static uint32_t s_press_start_ms = 0;
static bool s_long_sent = false;
static int s_clicks = 0;
static uint32_t s_release_ms = 0;

void btn_init(btn_cb_t cb)
{
    s_cb = cb;
    gpio_config_t cfg = {
        .pin_bit_mask = 1ULL << PIN_BTN,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&cfg);
    s_stable = gpio_get_level(PIN_BTN);
    s_last_reading = s_stable;
}

void btn_poll(void)
{
    int reading = gpio_get_level(PIN_BTN);
    if (reading != s_last_reading) {
        s_debounce_ms = esp_timer_get_time() / 1000;
        s_last_reading = reading;
    }
    uint32_t now = esp_timer_get_time() / 1000;
    if (now - s_debounce_ms <= BTN_DEBOUNCE_MS) return;

    if (reading != s_stable) {
        s_stable = reading;
        if (s_stable == 0) {
            s_press_start_ms = now;
            s_long_sent = false;
        } else {
            uint32_t held = now - s_press_start_ms;
            if (!s_long_sent && held < BTN_LONG_PRESS_MS) {
                s_clicks++;
                s_release_ms = now;
            }
        }
    }

    uint32_t held = now - s_press_start_ms;
    if (s_stable == 0 && !s_long_sent && held >= BTN_LONG_PRESS_MS) {
        s_long_sent = true;
        s_clicks = 0;
        if (s_cb) s_cb(BTN_EV_LONG);
    }
    /* 按住 5s = 清凭据重新配网（唯一的主动入口） */
    if (s_stable == 0 && held >= BTN_SETUP_HOLD_MS) {
        s_long_sent = true;
        s_clicks = 0;
        if (s_cb) s_cb(BTN_EV_SETUP);
        return;
    }

    if (s_clicks > 0 && s_stable == 1 && now - s_release_ms >= BTN_DOUBLE_GAP_MS) {
        btn_event_t ev = (s_clicks >= 2) ? BTN_EV_DOUBLE : BTN_EV_SINGLE;
        s_clicks = 0;
        if (s_cb) s_cb(ev);
    }
}
