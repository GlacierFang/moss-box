#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/rmt_tx.h"
#include "driver/rmt_encoder.h"
#include "esp_log.h"

#include "leds.h"
#include "config.h"

static const char *TAG = "leds";

/* WS2812 时序（纳秒）：0 = 0.4us 高 / 0.8us 低；1 = 0.8us 高 / 0.4us 低。
   bit 编码为一个 uint16：高 16 位是「高电平纳秒」，低 16 位是「低电平纳秒」。 */
#define RMT_RESOLUTION_HZ 10000000  /* 10MHz → 一格 0.1us */
#define NS_T0H 400
#define NS_T0L 850
#define NS_T1H 800
#define NS_T1L 450

static rmt_channel_handle_t s_chan;
static rmt_encoder_handle_t s_encoder;
static uint8_t s_buf[LED_COUNT * 24];   /* 每颗 24 bit，一格 1 字节 */
static uint8_t s_brightness = 200;
static bool s_grb = true;
static uint8_t s_last[LED_COUNT * 3];

esp_err_t leds_init(void)
{
    rmt_tx_channel_config_t tx_cfg = {
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .gpio_num = PIN_LED,
        .mem_block_symbols = 48,
        .resolution_hz = RMT_RESOLUTION_HZ,
        .trans_queue_depth = 4,
    };
    ESP_ERROR_CHECK(rmt_new_tx_channel(&tx_cfg, &s_chan));

    /* 把「每 bit 一个字节」的缓冲编成 WS2812 波形：
       高电平时长 = byte 号 0 为 T0H、非 0 为 T1H；低电平反之。 */
    rmt_bytes_encoder_config_t bytes_cfg = {
        .bit0 = {
            .level0 = 1, .duration0 = NS_T0H / 100,
            .level1 = 0, .duration1 = NS_T0L / 100,
        },
        .bit1 = {
            .level0 = 1, .duration0 = NS_T1H / 100,
            .level1 = 0, .duration1 = NS_T1L / 100,
        },
        .flags.msb_first = 1,
    };
    ESP_ERROR_CHECK(rmt_new_bytes_encoder(&bytes_cfg, &s_encoder));
    ESP_ERROR_CHECK(rmt_enable(s_chan));

    memset(s_last, 0, sizeof(s_last));
    ESP_LOGI(TAG, "ws2812 ready: %d leds, gpio %d", LED_COUNT, PIN_LED);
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

    size_t n = 0;
    for (int i = 0; i < LED_COUNT; i++) {
        uint8_t r = scaled[i * 3 + 0];
        uint8_t g = scaled[i * 3 + 1];
        uint8_t b = scaled[i * 3 + 2];
        uint8_t bytes[3];
        /* WS2812 的字节顺序是 G,R,B；s_grb 只决定「谁是谁」 */
        if (s_grb) { bytes[0] = g; bytes[1] = r; bytes[2] = b; }
        else       { bytes[0] = r; bytes[1] = g; bytes[2] = b; }
        for (int byte = 0; byte < 3; byte++) {
            for (int bit = 7; bit >= 0; bit--) {
                s_buf[n++] = (uint8_t)((bytes[byte] >> bit) & 1);
            }
        }
    }

    rmt_transmit_config_t tx_cfg = {.loop_count = 0};
    ESP_ERROR_CHECK(rmt_transmit(s_chan, s_encoder, s_buf, n, &tx_cfg));
    /* 等发完再返回：下一帧要覆盖 s_buf，不等就会改到正在发的数据 */
    ESP_ERROR_CHECK(rmt_tx_wait_all_done(s_chan, pdMS_TO_TICKS(100)));
}
