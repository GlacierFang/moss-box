#include <stdbool.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "driver/ledc.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"

#include "esp_lcd_panel_io.h"

#include "tjpgd.h"
#include "display.h"
#include "config.h"

static const char *TAG = "disp";

#define LCD_HOST         SPI2_HOST
#define LCD_PIXEL_CLOCK_HZ  (40 * 1000 * 1000)

/* ST7789 命令 */
#define ST7789_SWRESET  0x01
#define ST7789_SLPOUT   0x11
#define ST7789_INVOFF   0x20
#define ST7789_INVON    0x21
#define ST7789_NORON    0x13
#define ST7789_DISPON   0x29
#define ST7789_CASET    0x2A
#define ST7789_RASET    0x2B
#define ST7789_RAMWR    0x2C
#define ST7789_MADCTL   0x36
#define ST7789_COLMOD   0x3A

/* MADCTL 位 */
#define MADCTL_MY  0x80
#define MADCTL_MX  0x40
#define MADCTL_MV  0x20
#define MADCTL_BGR 0x08

/* 4 个旋转对应的 MADCTL（不含 BGR 位） */
static const uint8_t s_madctl[4] = {
    0x00,             /* rot0: 竖屏 240x320 */
    MADCTL_MV | MADCTL_MX,   /* rot1: 横屏 */
    MADCTL_MX | MADCTL_MY,   /* rot2: 竖屏 180° */
    MADCTL_MV | MADCTL_MY | MADCTL_MX,  /* rot3: 横屏 270° */
};

#define DISP_FIFO_SZ       8
#define DISP_SPI_CHUNK_ROWS 8

typedef struct {
    const uint8_t *jpeg;
    size_t jpeg_size;
    size_t jpeg_pos;
    uint8_t buf_idx;
    int prev_top;
    int row_y;
} decode_ctx_t;

static esp_lcd_panel_io_handle_t s_io;
static uint16_t *s_lines[2];
static uint8_t *s_pool;
static SemaphoreHandle_t s_lock;

static int  s_rot = 1;
static int  s_win_w = 320;
static int  s_win_h = 240;
static bool s_bgr = false;
static bool s_invert = true;

static volatile uint32_t s_done_count;
static uint32_t s_seen_done;
static uint8_t s_fifo[DISP_FIFO_SZ];
static uint8_t s_fifo_head, s_fifo_tail;
static volatile uint8_t s_busy[2];

static void disp_lock(void)
{
    if (s_lock) xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void disp_unlock(void)
{
    if (s_lock) xSemaphoreGive(s_lock);
}

static void on_color_trans_done(esp_lcd_panel_io_handle_t io,
                                esp_lcd_panel_io_event_data_t *edata,
                                void *user_ctx)
{
    (void)io; (void)edata; (void)user_ctx;
    s_done_count++;
    return false;
}

static void wait_buffer_free(uint8_t idx)
{
    while (s_busy[idx]) {
        uint32_t d = s_done_count;
        while (s_seen_done < d) {
            uint8_t done = s_fifo[s_fifo_head % DISP_FIFO_SZ];
            s_fifo_head++;
            if (s_busy[done]) s_busy[done]--;
            s_seen_done++;
        }
        taskYIELD();
    }
}

static void drain_all(void)
{
    while (s_busy[0] || s_busy[1]) {
        uint32_t d = s_done_count;
        while (s_seen_done < d) {
            uint8_t done = s_fifo[s_fifo_head % DISP_FIFO_SZ];
            s_fifo_head++;
            if (s_busy[done]) s_busy[done]--;
            s_seen_done++;
        }
        taskYIELD();
    }
}

static void lcd_cmd(uint8_t cmd, const uint8_t *params, int n)
{
    esp_lcd_panel_io_tx_param(s_io, cmd, params, n);
}

static void lcd_window(int x0, int y0, int x1, int y1)
{
    uint8_t c[4];
    c[0] = (uint8_t)(x0 >> 8); c[1] = (uint8_t)(x0 & 0xFF);
    c[2] = (uint8_t)(x1 >> 8); c[3] = (uint8_t)(x1 & 0xFF);
    lcd_cmd(ST7789_CASET, c, 4);
    c[0] = (uint8_t)(y0 >> 8); c[1] = (uint8_t)(y0 & 0xFF);
    c[2] = (uint8_t)(y1 >> 8); c[3] = (uint8_t)(y1 & 0xFF);
    lcd_cmd(ST7789_RASET, c, 4);
    lcd_cmd(ST7789_RAMWR, NULL, 0);
}

static void lcd_write_pixels(int x0, int y0, int w, int h, const uint16_t *px)
{
    lcd_window(x0, y0, x0 + w - 1, y0 + h - 1);
    esp_lcd_panel_io_tx_color(s_io, x0, y0, (uint32_t)w * (uint32_t)h, px,
                             (uint32_t)w * (uint32_t)h * sizeof(uint16_t));
}

static void flush_line_block(uint8_t idx, int y_start)
{
    const uint16_t *base = s_lines[idx];
    int rows = DISP_LINE_H;
    if (y_start + rows > s_win_h) rows = s_win_h - y_start;
    if (rows <= 0) return;
    for (int r = 0; r < rows; r += DISP_SPI_CHUNK_ROWS) {
        int chunk = rows - r;
        if (chunk > DISP_SPI_CHUNK_ROWS) chunk = DISP_SPI_CHUNK_ROWS;
        s_fifo[s_fifo_tail % DISP_FIFO_SZ] = idx;
        s_fifo_tail++;
        s_busy[idx]++;
        lcd_write_pixels(0, y_start + r, s_win_w, chunk,
                         base + (size_t)r * DISP_MAX_W);
    }
}

static size_t jpeg_in(JDEC *jd, uint8_t *buf, size_t len)
{
    decode_ctx_t *c = (decode_ctx_t *)jd->device;
    if (buf == NULL) {
        c->jpeg_pos += len;
        return len;
    }
    if (c->jpeg_pos >= c->jpeg_size) return 0;
    size_t remain = c->jpeg_size - c->jpeg_pos;
    if (remain > len) remain = len;
    memcpy(buf, c->jpeg + c->jpeg_pos, remain);
    c->jpeg_pos += remain;
    return remain;
}

static int mcu_out(JDEC *jd, void *bitmap, JRECT *rect)
{
    decode_ctx_t *c = (decode_ctx_t *)jd->device;
    const uint16_t *src = (const uint16_t *)bitmap;
    int rx = rect->right - rect->left + 1;
    int ry = rect->bottom - rect->top + 1;

    if (c->prev_top >= 0 && rect->top != c->prev_top) {
        flush_line_block(c->buf_idx, c->row_y);
        c->row_y += DISP_LINE_H;
        uint8_t next = c->buf_idx ^ 1u;
        wait_buffer_free(next);
        c->buf_idx = next;
    }
    c->prev_top = rect->top;

    uint16_t *dst = s_lines[c->buf_idx];
    for (int j = 0; j < ry; j++) {
        int dy = rect->top + j;
        if (dy < 0 || dy >= s_win_h) continue;
        uint16_t *drow = dst + (size_t)dy * DISP_MAX_W;
        const uint16_t *srow = src + j * rx;
        for (int i = 0; i < rx; i++) {
            int dx = rect->left + i;
            if (dx < 0 || dx >= s_win_w) continue;
            drow[dx] = srow[i];
        }
    }
    return 1;
}

esp_err_t display_init(void)
{
    spi_bus_config_t buscfg = {
        .sclk_io_num = PIN_SCL,
        .mosi_io_num = PIN_SDA,
        .miso_io_num = -1,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = DISP_MAX_W * DISP_LINE_H * 2,
    };
    s_lock = xSemaphoreCreateMutex();
    ESP_ERROR_CHECK(s_lock ? ESP_OK : ESP_ERR_NO_MEM);

    ESP_ERROR_CHECK(spi_bus_initialize(LCD_HOST, &buscfg, SPI_DMA_CH_AUTO));

    esp_lcd_panel_io_spi_config_t io_cfg = {
        .dc_gpio_num = PIN_DC,
        .cs_gpio_num = PIN_CS,
        .pclk_hz = LCD_PIXEL_CLOCK_HZ,
        .lcd_cmd_bits = 8,
        .lcd_param_bits = 8,
        .spi_mode = 0,
        .trans_queue_depth = 10,
        .on_color_trans_done = on_color_trans_done,
        .user_ctx = NULL,
    };
    ESP_ERROR_CHECK(esp_lcd_new_panel_io_spi(LCD_HOST, &io_cfg, &s_io));

    /* 硬复位 */
    gpio_config_t rst_cfg = {
        .pin_bit_mask = 1ULL << PIN_RST,
        .mode = GPIO_MODE_OUTPUT,
    };
    ESP_ERROR_CHECK(gpio_config(&rst_cfg));
    gpio_set_level(PIN_RST, 0);
    vTaskDelay(pdMS_TO_TICKS(20));
    gpio_set_level(PIN_RST, 1);
    vTaskDelay(pdMS_TO_TICKS(120));

    lcd_cmd(ST7789_SWRESET, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(150));
    lcd_cmd(ST7789_SLPOUT, NULL, 0);
    vTaskDelay(pdMS_TO_TICKS(120));
    uint8_t colmod = 0x55;      /* 16bpp */
    lcd_cmd(ST7789_COLMOD, &colmod, 1);
    lcd_cmd(ST7789_NORON, NULL, 0);

    disp_lock();
    display_set_rotation(s_rot);
    display_set_invert(s_invert);
    disp_unlock();

    lcd_cmd(ST7789_DISPON, NULL, 0);

    for (int i = 0; i < 2; i++) {
        s_lines[i] = heap_caps_malloc(DISP_LINE_BYTES,
                                    MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL);
        if (!s_lines[i]) {
            s_lines[i] = heap_caps_malloc(DISP_LINE_BYTES, MALLOC_CAP_DMA);
        }
        ESP_ERROR_CHECK(s_lines[i] ? ESP_OK : ESP_ERR_NO_MEM);
    }

    s_pool = heap_caps_malloc(DISP_TJPGD_POOL, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s_pool) {
        s_pool = heap_caps_malloc(DISP_TJPGD_POOL, MALLOC_CAP_8BIT);
    }
    ESP_ERROR_CHECK(s_pool ? ESP_OK : ESP_ERR_NO_MEM);

    /* 背光：LEDC PWM */
    ledc_timer_config_t timer_cfg = {
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .duty_resolution = LEDC_TIMER_8_BIT,
        .timer_num = LEDC_TIMER_0,
        .freq_hz = 5000,
        .clk_cfg = LEDC_AUTO_CLK,
    };
    ESP_ERROR_CHECK(ledc_timer_config(&timer_cfg));
    ledc_channel_config_t ch_cfg = {
        .gpio_num = PIN_BL,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel = LEDC_CHANNEL_0,
        .timer_sel = LEDC_TIMER_0,
        .duty = 0,
        .hpoint = 0,
    };
    ESP_ERROR_CHECK(ledc_channel_config(&ch_cfg));

    ESP_LOGI(TAG, "display ready: rot=%d window=%dx%d", s_rot, s_win_w, s_win_h);
    return ESP_OK;
}

int  display_rotation(void) { return s_rot; }
int  display_width(void)  { return s_win_w; }
int  display_height(void) { return s_win_h; }

esp_err_t display_set_rotation(int rot)
{
    if (rot < 0 || rot > 3) return ESP_ERR_INVALID_ARG;
    s_rot = rot;
    s_win_w = (rot % 2) ? DISP_MAX_W : DISP_NATIVE_W;   /* 1/3 横屏 320x240 */
    s_win_h = (rot % 2) ? DISP_NATIVE_H : DISP_MAX_H;   /* 0/2 竖屏 240x320 */
    uint8_t mad = s_madctl[rot] | (s_bgr ? MADCTL_BGR : 0);
    lcd_cmd(ST7789_MADCTL, &mad, 1);
    ESP_LOGI(TAG, "rotation=%d window=%dx%d madctl=0x%02x", rot, s_win_w, s_win_h, mad);
    return ESP_OK;
}

esp_err_t display_set_invert(bool on)
{
    s_invert = on;
    lcd_cmd(on ? ST7789_INVON : ST7789_INVOFF, NULL, 0);
    return ESP_OK;
}

esp_err_t display_set_rgb_order(bool bgr)
{
    s_bgr = bgr;
    uint8_t mad = s_madctl[s_rot] | (s_bgr ? MADCTL_BGR : 0);
    lcd_cmd(ST7789_MADCTL, &mad, 1);
    return ESP_OK;
}

void display_set_backlight(uint8_t level)
{
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, level);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

esp_err_t display_draw_jpeg(const uint8_t *jpeg, size_t len, uint32_t *decode_ms)
{
    decode_ctx_t ctx = {
        .jpeg = jpeg, .jpeg_size = len, .jpeg_pos = 0,
        .buf_idx = 0, .prev_top = -1, .row_y = 0,
    };

    JDEC jd;
    JRESULT rc;
    uint32_t t0;
    esp_err_t ret = ESP_OK;

    disp_lock();

    rc = jd_prepare(&jd, jpeg_in, s_pool, DISP_TJPGD_POOL, &ctx);
    if (rc != JDR_OK) {
        ESP_LOGE(TAG, "jd_prepare failed: %d", rc);
        ret = ESP_ERR_INVALID_RESPONSE;
        goto out;
    }

    t0 = esp_timer_get_time();
    rc = jd_decomp(&jd, mcu_out, 0);
    if (rc != JDR_OK) {
        ESP_LOGE(TAG, "jd_decomp failed: %d", rc);
        ret = ESP_FAIL;
        goto out;
    }
    flush_line_block(ctx.buf_idx, ctx.row_y);
    drain_all();

    if (decode_ms) {
        *decode_ms = (uint32_t)((esp_timer_get_time() - t0) / 1000);
    }

out:
    disp_unlock();
    return ret;
}

esp_err_t display_clear(uint16_t color)
{
    if (!s_lines[0]) return ESP_ERR_INVALID_STATE;
    disp_lock();
    for (int b = 0; b < 2; b++) {
        uint16_t *p = s_lines[b];
        for (int i = 0; i < DISP_MAX_W * DISP_LINE_H; i++) p[i] = color;
    }
    for (int y = 0; y < s_win_h; y += DISP_LINE_H) {
        uint8_t idx = s_busy[0] ? 1 : 0;
        wait_buffer_free(idx);
        flush_line_block(idx, y);
    }
    drain_all();
    disp_unlock();
    return ESP_OK;
}

esp_err_t display_fill_rect(int x, int y, int w, int h, uint16_t color)
{
    if (!s_lines[0]) return ESP_ERR_INVALID_STATE;
    if (w <= 0 || h <= 0) return ESP_OK;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x >= s_win_w || y >= s_win_h) return ESP_OK;
    if (x + w > s_win_w) w = s_win_w - x;
    if (y + h > s_win_h) h = s_win_h - y;
    if (w <= 0 || h <= 0) return ESP_OK;

    disp_lock();
    for (int row = 0; row < h; row += DISP_LINE_H) {
        int rows = h - row;
        if (rows > DISP_LINE_H) rows = DISP_LINE_H;
        uint8_t idx = s_busy[0] ? 1 : 0;
        wait_buffer_free(idx);
        uint16_t *base = s_lines[idx];
        for (int r = 0; r < rows; r++) {
            uint16_t *dst = base + (size_t)r * DISP_MAX_W;
            for (int c = 0; c < DISP_MAX_W; c++) dst[c] = 0x0000;
            for (int c = x; c < x + w; c++) dst[c] = color;
        }
        for (int r = 0; r < rows; r += DISP_SPI_CHUNK_ROWS) {
            int chunk = rows - r;
            if (chunk > DISP_SPI_CHUNK_ROWS) chunk = DISP_SPI_CHUNK_ROWS;
            s_fifo[s_fifo_tail % DISP_FIFO_SZ] = idx;
            s_fifo_tail++;
            s_busy[idx]++;
            lcd_write_pixels(0, y + row + r, s_win_w, chunk,
                             base + (size_t)r * DISP_MAX_W);
        }
    }
    drain_all();
    disp_unlock();
    return ESP_OK;
}

esp_err_t display_blit(int x, int y, const uint16_t *pixels, int w, int h)
{
    if (!s_lines[0] || !pixels) return ESP_ERR_INVALID_STATE;
    if (w <= 0 || h <= 0) return ESP_OK;
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x >= s_win_w || y >= s_win_h) return ESP_OK;
    if (x + w > s_win_w) w = s_win_w - x;
    if (y + h > s_win_h) h = s_win_h - y;
    if (w <= 0 || h <= 0) return ESP_OK;

    disp_lock();
    for (int row = 0; row < h; row += DISP_LINE_H) {
        int rows = h - row;
        if (rows > DISP_LINE_H) rows = DISP_LINE_H;
        uint8_t idx = s_busy[0] ? 1 : 0;
        wait_buffer_free(idx);
        uint16_t *base = s_lines[idx];
        for (int r = 0; r < rows; r++) {
            uint16_t *dst = base + (size_t)r * DISP_MAX_W;
            for (int c = 0; c < DISP_MAX_W; c++) dst[c] = 0x0000;
            const uint16_t *src = pixels + (size_t)(row + r) * w;
            for (int c = 0; c < w; c++) dst[x + c] = src[c];
        }
        for (int r = 0; r < rows; r += DISP_SPI_CHUNK_ROWS) {
            int chunk = rows - r;
            if (chunk > DISP_SPI_CHUNK_ROWS) chunk = DISP_SPI_CHUNK_ROWS;
            s_fifo[s_fifo_tail % DISP_FIFO_SZ] = idx;
            s_fifo_tail++;
            s_busy[idx]++;
            lcd_write_pixels(0, y + row + r, s_win_w, chunk,
                             base + (size_t)r * DISP_MAX_W);
        }
    }
    drain_all();
    disp_unlock();
    return ESP_OK;
}
