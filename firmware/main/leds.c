#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/rmt_tx.h"
#include "esp_log.h"

#include "leds.h"
#include "config.h"

static const char *TAG = "leds";

/* RMT 分辨率：160MHz / 16 = 10MHz，一格 0.1us。
   WS2812 一位 1.25us：0 高 0.4 / 0 低 0.8；1 高 0.8 / 1 低 0.4。 */
#define RMT_CLK_DIV       16
#define RMT_RESOLUTION_HZ 10000000
#define T0H               4
#define T0L               8
#define T1H               8
#define T1L               4

static rmt_channel_handle_t s_chan;
static rmt_item32_t s_items[LED_COUNT * 24];
static uint8_t s_brightness = 200;
static bool s_grb = true;
static uint8_t s_last[LED_COUNT * 3];

esp_err_t leds_init(void)
{
    rmt_config_t rmt_cfg = {
        .clk_div = RMT_CLK_DIV,
        .mem_block_num = 1,
        .resolution_hz = RMT_RESOLUTION_HZ,
        .flags = 0,
    };
    ESP_ERROR_CHECK(rmt_new_tx_channel(rmt_cfg, RMT_CHANNEL_0, &s_chan));

    rmt_tx_channel_config_t tx_cfg = {
        .loop_en = false,
        .carrier_en = false,
        .idle_output_en = true,
        .idle_level = RMT_IDLE_LEVEL_LOW,
        .clk_div = RMT_CLK_DIV,
        .mem_block_num = 1,
        .resolution_hz = RMT_RESOLUTION_HZ,
        .trans_queue_depth = 4,
        .flags = 0,
    };
    ESP_ERROR_CHECK(rmt_tx_channel_config(s_chan, &tx_cfg));

    memset(s_last, 0, sizeof(s_last));
    ESP_LOGI(TAG, "ws2812 ready: %d leds", LED_COUNT);
    return ESP_OK;
}

void leds_set_brightness(uint8_t level)
{
    if (level < 1) level = 1;
    s_brightness = level;
}

void leds_set_order_grb(bool grb)
{
    s_grb = grb;
}

void leds_set(const uint8_t *rgb)
{
    if (!rgb || !s_chan) return;

    uint8_t scaled[LED_COUNT * 3];
    for (int i = 0; i < LED_COUNT * 3; i++) {
        scaled[i] = (uint8_t)((rgb[i] * s_brightness) / 255);
    }
    if (memcmp(scaled, s_last, sizeof(scaled)) == 0) return;
    memcpy(s_last, scaled, sizeof(scaled));

    int item = 0;
    for (int i = 0; i < LED_COUNT; i++) {
        uint8_t r = scaled[i * 3 + 0];
        uint8_t g = scaled[i * 3 + 1];
        uint8_t b = scaled[i * 3 + 2];
        /* WS2812 的字节顺序是 G,R,B；s_grb 只决定「谁是谁」 */
        uint8_t bytes[3];
        if (s_grb) { bytes[0] = g; bytes[1] = r; bytes[2] = b; }
        else       { bytes[0] = r; bytes[1] = g; bytes[2] = b; }
        for (int byte = 0; byte < 3; byte++) {
            for (int bit = 7; bit >= 0; bit--) {
                int one = (bytes[byte] >> bit) & 1;
                s_items[item].level0 = 1;
                s_items[item].duration0 = one ? T1H : T0H;
                s_items[item].level1 = 0;
                s_items[item].duration1 = one ? T1L : T0L;
                item++;
            }
        }
    }
    ESP_ERROR_CHECK(rmt_transmit(s_chan, s_items, item, true));
}
