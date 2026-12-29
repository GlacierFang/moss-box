/*
 * ST7789 显示 + TJpgDec 流式解码（moss-box）
 *
 * 自己实现面板驱动（不用 esp_lcd 的 st7789 驱动），原因：
 *   后台的「显示与灯珠」要**运行时**改旋转(0..3)/反色/色彩序，
 *   esp_lcd 的 st7789 驱动把 MADCTL 藏在初始化里，改不了。
 *   自己发 MADCTL(0x36)/INVON(0x21)/INVOFF(0x20) 就能随时切。
 *
 * 管线：服务端整帧 JPEG → TJpgDec 按 16x16 MCU 解码 → 散射进 line buffer → SPI DMA 直刷
 *
 * 坐标：屏原生 240x320；服务端渲染的是 320x240 的帧。
 *   旋转 1/3 → 显示窗口 320x240（帧完整）；旋转 0/2 → 窗口 240x320（帧被裁，和旧版一致）。
 */
#ifndef MOSSBOX_DISPLAY_H
#define MOSSBOX_DISPLAY_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include "esp_err.h"
#include "config.h"   /* DISP_MAX_W / DISP_NATIVE_W 等 */

#define DISP_LINE_BYTES  (DISP_MAX_W * DISP_LINE_H * 2)
#define DISP_TJPGD_POOL  4096

esp_err_t display_init(void);

/* 旋转 0..3（0/2 竖屏 240x320，1/3 横屏 320x240） */
esp_err_t display_set_rotation(int rot);
int  display_rotation(void);
int  display_width(void);
int  display_height(void);

/* 反色 / 色彩序（BGR） */
esp_err_t display_set_invert(bool on);
esp_err_t display_set_rgb_order(bool bgr);

/* 背光 0..255 */
void     display_set_backlight(uint8_t level);

/* 解码并刷一整屏 JPEG（阻塞约 10~30ms）。jpeg 在调用期间必须保持有效。 */
esp_err_t display_draw_jpeg(const uint8_t *jpeg, size_t len, uint32_t *decode_ms);

esp_err_t display_clear(uint16_t color);
esp_err_t display_fill_rect(int x, int y, int w, int h, uint16_t color);
esp_err_t display_blit(int x, int y, const uint16_t *pixels, int w, int h);

#endif /* MOSSBOX_DISPLAY_H */
