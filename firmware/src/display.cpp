#include "display.h"
#include "config.h"
#include "settings.h"
#include <Arduino.h>
#include <LovyanGFX.hpp>

class LGFX : public lgfx::LGFX_Device {
  lgfx::Panel_ST7789 _panel_instance;
  lgfx::Bus_SPI      _bus_instance;
  lgfx::Light_PWM    _light_instance;

 public:
  // ★ 必须把背光实例挂到面板上，否则 Light_PWM::init 永远不会被调用 → 背光脚没被驱动、屏幕全黑
  // ★ 面板要挂两样东西：总线(SPI) 和 背光。少了 setBus → init() 不做任何 SPI 写 → 背光亮但全是黑
  LGFX() {
    _panel_instance.setBus(&_bus_instance);
    _panel_instance.setLight(&_light_instance);
    setPanel(&_panel_instance);
  }

  // 按运行时设置配置总线/面板/背光（必须在 init() 之前调用）
  void applySettings(const DevSettings &s) {
    {
      auto cfg = _bus_instance.config();
      cfg.spi_host    = SPI2_HOST;
      cfg.spi_mode    = 0;
      cfg.freq_write  = 40000000;
      cfg.freq_read   = 16000000;
      cfg.spi_3wire   = false;
      cfg.use_lock    = true;
      cfg.dma_channel = SPI_DMA_CH_AUTO;
      cfg.pin_sclk    = PIN_SCL;
      cfg.pin_mosi    = PIN_SDA;
      cfg.pin_miso    = -1;
      cfg.pin_dc      = PIN_DC;
      _bus_instance.config(cfg);
    }
    {
      auto cfg = _panel_instance.config();
      cfg.pin_cs          = PIN_CS;
      cfg.pin_rst         = PIN_RST;
      cfg.pin_busy        = -1;
      cfg.panel_width     = SCREEN_PANEL_W;
      cfg.panel_height    = SCREEN_PANEL_H;
      cfg.offset_x        = 0;
      cfg.offset_y        = 0;
      cfg.offset_rotation = 0;
      cfg.readable        = false;
      cfg.invert          = (s.invert != 0);
      cfg.rgb_order       = (s.rgbOrder != 0);
      cfg.dlen_16bit      = false;
      cfg.bus_shared      = false;
      _panel_instance.config(cfg);
    }
    {
      auto cfg = _light_instance.config();
      cfg.pin_bl      = PIN_BL;
      cfg.invert      = false;
      cfg.freq        = 44100;
      cfg.pwm_channel = 7;
      _light_instance.config(cfg);
    }
  }

  // 运行时应用设置（后台下发 cfg，不重启）：色彩序 → 重发 MADCTL；旋转；反色
  void applyRuntime(const DevSettings &s) {
    auto pc = _panel_instance.config();
    pc.rgb_order = (s.rgbOrder != 0);
    pc.invert = (s.invert != 0);
    _panel_instance.config(pc);
    setRotation(s.rot);
    // ★ LovyanGFX 的 Panel_LCD::setInvert 发的是 (invert ^ _cfg.invert)；cfg.invert 已设成目标值，
    //   这里必须传 false，否则 1^1=0 → 发 INVOFF 白忙一场
    invertDisplay(false);
  }
};

static LGFX tft;

void displayInit(const DevSettings &s) {
  tft.applySettings(s);
  bool ok = tft.init();
  Serial.printf("[disp] init=%d w=%d h=%d\n", ok ? 1 : 0, (int)tft.width(), (int)tft.height());
  tft.setRotation(s.rot);
  tft.setBrightness(0);
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(middle_center);
  tft.setFont(&fonts::Font0);
  tft.setTextSize(1);
}

void displayFillBlack() {
  tft.fillScreen(TFT_BLACK);
}

void displaySetBacklight(uint8_t level) {
  tft.setBrightness(level);
}

void displayShowJpeg(const uint8_t *data, size_t len) {
  if (!data || len == 0) return;
  tft.drawJpg(data, len, 0, 0);
}

// 统一的“状态屏”：标题 + 最多三行说明，黑底
void displayShowStatus(const char *title, const char *l1, const char *l2, const char *l3, uint8_t backlight) {
  tft.setBrightness(backlight);
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(middle_center);
  tft.setFont(&fonts::Font0);
  tft.setTextSize(1);
  int cx = tft.width() / 2;
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  if (title && *title) tft.drawString(title, cx, 30);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  if (l1 && *l1) tft.drawString(l1, cx, 70);
  if (l2 && *l2) tft.drawString(l2, cx, 100);
  if (l3 && *l3) tft.drawString(l3, cx, 130);
}

void displayApplyRuntime(const DevSettings &s) {
  tft.applyRuntime(s);
}

int displayWidth() { return tft.width(); }
int displayHeight() { return tft.height(); }

void displayShowBoot(const DevSettings &s) {
  char p1[48], p2[64], p3[48];
  snprintf(p1, sizeof(p1), "fw %s", FW_VERSION);
  snprintf(p2, sizeof(p2), "rot=%d inv=%d rgb=%d", (int)s.rot, (int)s.invert, (int)s.rgbOrder);
  snprintf(p3, sizeof(p3), "led=%s brt=%d", s.ledGrb ? "GRB" : "RGB", (int)s.ledBrightness);
  displayShowStatus("moss-box selftest", p1, p2, p3, 255);
  // 三色条：反色 / 色彩序 一眼可见（红蓝对调 = BGR 开着）
  int w = tft.width(), h = tft.height();
  int bw = w / 3, y0 = h - 46;
  tft.fillRect(0, y0, bw, 40, TFT_RED);
  tft.fillRect(bw, y0, bw, 40, TFT_GREEN);
  tft.fillRect(bw * 2, y0, bw, 40, TFT_BLUE);
  tft.setTextColor(TFT_BLACK, TFT_WHITE);
  tft.drawString("R", bw / 2, y0 + 20);
  tft.drawString("G", bw + bw / 2, y0 + 20);
  tft.drawString("B", bw * 2 + bw / 2, y0 + 20);
}

void displayShowProvision(const char *apSsid, int clients) {
  char l1[64], l3[48];
  snprintf(l1, sizeof(l1), "AP: %s", apSsid);
  snprintf(l3, sizeof(l3), "clients: %d", clients);
  displayShowStatus("moss-box Wi-Fi setup", l1, "http://192.168.4.1", l3, 200);
  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.drawString("short press button to exit", tft.width() / 2, 175);
}
