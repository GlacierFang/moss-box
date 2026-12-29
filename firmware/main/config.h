#pragma once

/* ==================== 固件版本 ==================== */
#define FW_VERSION "0.2.0"

/* ==================== 引脚（ESP32-C3 SuperMini，Type-C 朝上）====================
   与 Arduino 版完全一致（那套接线已实机验证过），只是底层换了 IDF。 */
#define PIN_SCL 4     /* 屏 SPI 时钟 */
#define PIN_SDA 6     /* 屏 SPI 数据 MOSI */
#define PIN_DC  5     /* 屏 数据/命令 */
#define PIN_CS  7     /* 屏 片选 */
#define PIN_RST 10    /* 屏 硬件复位 */
#define PIN_BL  3     /* 屏 背光（LEDC PWM） */
#define PIN_LED 1     /* WS2812 数据 */
#define PIN_BTN 0     /* 物理按键（内部上拉，按下接地） */

/* ==================== 屏（ST7789）====================
   屏原生 240x320 竖屏；服务端渲染的是 320x240 的帧。
   旋转 1/3 时显示窗口正好是 320x240（帧完整显示）；
   旋转 0/2 时窗口是 240x320，帧会被裁掉一截 —— 和 Arduino 版行为一致。 */
#define DISP_NATIVE_W 240
#define DISP_NATIVE_H 320
#define DISP_MAX_W    320
#define DISP_MAX_H    320
#define DISP_LINE_H   16

/* ==================== 灯带 ==================== */
#define LED_COUNT 6

/* ==================== 协议 ==================== */
#define PROTO_HEADER_LEN 19     /* 1B 背光 + 6xRGB */
#define FRAME_MAX_BYTES  32768
#define DEFAULT_WS_PORT  18861
#define WS_PATH          "/device"

/* ==================== 配网 ==================== */
#define PROV_AP_PREFIX     "moss-box-setup-"
#define PROV_DEFAULT_HOST  "192.168.31.193"
#define PROV_DEFAULT_PORT  DEFAULT_WS_PORT

/* ==================== 按键时序 ==================== */
#define BTN_DEBOUNCE_MS    25
#define BTN_LONG_PRESS_MS  1000
#define BTN_DOUBLE_GAP_MS  300
#define BTN_SETUP_HOLD_MS  5000   /* 长按 5s = 清凭据重新配网 */
