#pragma once

// ==================== 固件版本 ====================
#define FW_VERSION "0.1.23"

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
// 0.1.23 状态机：**只有 NVS 里没有凭据才进配网**。
// 有凭据但连不上 → 守候模式（保留凭据、后台重连），不再强制要求重新配网。
#define STA_CONNECT_TIMEOUT_MS 20000   // 单次连接尝试的上限（冷启动首扫 + DHCP 慢，15s 不够用）
#define STA_CONNECT_ATTEMPTS   3       // 开机连网最多试几次（累计 60s）
#define STA_WATCH_RETRY_MS    15000    // 守候模式下的重连间隔
// 长按 5s = 清除 Wi-Fi 凭据并重新配网（唯一的「主动改 Wi-Fi」入口）
#define BTN_SETUP_HOLD_MS      5000

// ==================== 按键时序 ====================
#define BTN_DEBOUNCE_MS        25
#define BTN_LONG_PRESS_MS      1000   // 上报 long_press
#define BTN_DOUBLE_GAP_MS      300

// ==================== 网络重连 ====================
#define WS_RETRY_MIN_MS        1000
#define WS_RETRY_MAX_MS        5000
