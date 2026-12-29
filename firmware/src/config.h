#pragma once

// ==================== 固件版本 ====================
#define FW_VERSION "0.1.18"

// ==================== 引脚（ESP32-C3 SuperMini，Type-C 朝上） ====================
#define PIN_SCL 4    // 屏 SPI 时钟
#define PIN_SDA 6    // 屏 SPI 数据 MOSI
#define PIN_DC  5    // 屏 数据/命令
#define PIN_CS  7    // 屏 片选
#define PIN_RST 10   // 屏 硬件复位
#define PIN_BL  3    // 屏 背光 PWM
#define PIN_LED 1    // WS2812 数据
#define PIN_BTN 0    // 物理按键（内部上拉，按下接地）

// 上电自检：灯带全红 + 背光拉满 3 秒（验接线；正式用可改 0）
#define SELFTEST_ON_BOOT 1

// ==================== 屏幕校准（内置出厂默认） ====================
// 这些是“出厂默认值”，会被 NVS 里的网页设置覆盖；
// 网页：按住 5 秒进设置模式 → AP 热点 → 192.168.4.1 → 显示与灯珠
#define DISP_ROTATION     1       // 0..3；1 = 横屏 320x240
#define DISP_INVERT       false
#define DISP_RGB_ORDER    false   // false=RGB 正常, true=BGR
#define SCREEN_PANEL_W    240
#define SCREEN_PANEL_H    320

// ==================== 灯带 ====================
#define LED_COUNT 6
#define LED_BRIGHTNESS 200        // NeoPixel 驱动级亮度（内置默认，网页可调）
#define LED_ORDER_GRB   true      // true=GRB(WS2812B 常见), false=RGB

// ==================== 协议 ====================
#define PROTO_HEADER_LEN 19       // 1B 背光 + 6xRGB
#define FRAME_MAX_BYTES  32768    // 静态接收缓冲上限
#define DEFAULT_WS_PORT  18861

// ==================== 配网 ====================
#define PROV_AP_PREFIX        "moss-box-setup-"
#define PROV_DEFAULT_HOST     "192.168.31.193"
#define PROV_DEFAULT_PORT     DEFAULT_WS_PORT
#define STA_CONNECT_TIMEOUT_MS 12000
#define STA_RETRY_COUNT        30
#define STA_RETRY_GAP_MS       2000
// 上电后 Wi-Fi 连不上时：不进配网，改成在后台自己重试（免得每次重启都要人重新配网）
#define STA_OUTER_ROUNDS       40      // 外层重试轮数
#define STA_OUTER_GAP_MS       15000   // 每轮之间的间隔
#define AP_MAX_WAIT_MS         0      // 0 = 配网模式无限等待

// ==================== 按键时序 ====================
#define BTN_DEBOUNCE_MS        25
#define BTN_LONG_PRESS_MS      1000   // 上报 long_press
#define BTN_SETUP_HOLD_MS      5000   // 按住 5s 进入配网
#define BTN_DOUBLE_GAP_MS      300

// ==================== 网络重连 ====================
#define WS_RETRY_MIN_MS        1000
#define WS_RETRY_MAX_MS        5000
