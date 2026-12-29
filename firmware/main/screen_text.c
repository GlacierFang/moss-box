#include <string.h>

#include "screen_text.h"
#include "ascii_font.h"
#include "display.h"
#include "config.h"

#define TEXT_MAX_SCALE 4

/* 整行画布：320 x 16 像素 = 10240 字节（内部 SRAM）。
   先把整行栅格化到画布，再一次 blit 出去 —— 否则每个字符都会把上一段擦掉。 */
static uint16_t s_canvas[DISP_MAX_W * DISP_LINE_H];

void screen_text_draw(const char *s, int x, int y, uint16_t color, int scale)
{
    if (!s) return;
    if (scale < 1) scale = 1;
    if (scale > TEXT_MAX_SCALE) scale = TEXT_MAX_SCALE;

    const int ch = ASCII_FONT_H * scale;
    const int adv = SCREEN_TEXT_ADVANCE(scale);
    const int width = display_width();

    for (int band = 0; band < ch; band += DISP_LINE_H) {
        int rows = ch - band;
        if (rows > DISP_LINE_H) rows = DISP_LINE_H;

        for (int i = 0; i < DISP_MAX_W * rows; i++) s_canvas[i] = 0x0000;

        int cx = x;
        for (const char *p = s; *p; p++) {
            if (cx >= width) break;
            const uint8_t *g = ascii_font_glyph(*p);
            if (!g) { cx += adv; continue; }
            for (int col = 0; col < ASCII_FONT_W; col++) {
                for (int row = 0; row < ASCII_FONT_H; row++) {
                    if (!(g[col] & (1 << row))) continue;
                    for (int dy = 0; dy < scale; dy++) {
                        int sy = row * scale + dy;
                        if (sy < band || sy >= band + rows) continue;
                        for (int dx = 0; dx < scale; dx++) {
                            int px = cx + col * scale + dx;
                            if (px < 0 || px >= DISP_MAX_W) continue;
                            s_canvas[(sy - band) * DISP_MAX_W + px] = color;
                        }
                    }
                }
            }
            cx += adv;
        }

        display_blit(0, y + band, s_canvas, DISP_MAX_W, rows);
    }
}

void screen_text_draw_centered(const char *s, int y, uint16_t color, int scale)
{
    int w = screen_text_width(s, scale);
    int x = (display_width() - w) / 2;
    if (x < 0) x = 0;
    screen_text_draw(s, x, y, color, scale);
}

int screen_text_width(const char *s, int scale)
{
    if (!s) return 0;
    if (scale < 1) scale = 1;
    if (scale > TEXT_MAX_SCALE) scale = TEXT_MAX_SCALE;
    int n = 0;
    for (const char *p = s; *p; p++) n++;
    if (n == 0) return 0;
    return n * SCREEN_TEXT_ADVANCE(scale) - scale;
}

int screen_text_height(int scale)
{
    if (scale < 1) scale = 1;
    if (scale > TEXT_MAX_SCALE) scale = TEXT_MAX_SCALE;
    return ASCII_FONT_H * scale;
}
