/* WS2812 灯带（6 颗）—— RMT 发时序，不依赖 Arduino 的 NeoPixel 库 */
#ifndef MOSSBOX_LEDS_H
#define MOSSBOX_LEDS_H

#include <stdint.h>
#include "esp_err.h"

esp_err_t leds_init(void);

/* rgb: LED_COUNT * 3 字节（R,G,B 顺序，字节序由 leds_set_order_grb 决定） */
void leds_set(const uint8_t *rgb);
void leds_set_brightness(uint8_t level);
void leds_set_order_grb(bool grb);

#endif /* MOSSBOX_LEDS_H */
