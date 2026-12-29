/*
 * 屏上 ASCII 文字（配网引导/状态用）
 *
 * 设备端不放中文字库（要几 MB）：屏上只留一套 5x7 点阵（ascii_font.h），
 * 业务文字（中文）一律由服务端渲染进 JPEG 推过来。
 */
#ifndef MOSSBOX_SCREEN_TEXT_H
#define MOSSBOX_SCREEN_TEXT_H

#include <stdint.h>

#define SCREEN_TEXT_ADVANCE(scale)  ((6) * (scale))

void screen_text_draw(const char *s, int x, int y, uint16_t color, int scale);
void screen_text_draw_centered(const char *s, int y, uint16_t color, int scale);
int  screen_text_width(const char *s, int scale);
int  screen_text_height(int scale);

#endif /* MOSSBOX_SCREEN_TEXT_H */
