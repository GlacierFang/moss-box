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
};

static LGFX tft;

void displayInit(const DevSettings &s) {
  tft.applySettings(s);
  bool ok = tft.init();
  Serial.printf("[disp] init=%d w=%d h=%d\n", ok ? 1 : 0, (int)tft.width(), (int)tft.height());
  tft.setRotation(s.rot);
  tft.setBrightness(0);
  tft.fillScreen(TFT_BLACK);
  // 开机先画一行版本号：背光一亮就能确认屏和总线是通的
  tft.setTextDatum(middle_center);
  tft.setFont(&fonts::Font0);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString("moss-box " FW_VERSION, tft.width() / 2, tft.height() / 2);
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

void displayShowProvision(const char *apSsid) {
  tft.setBrightness(200);
  tft.fillScreen(TFT_BLACK);
  tft.setTextDatum(middle_center);
  tft.setFont(&fonts::Font0);
  tft.setTextSize(1);
  tft.setTextColor(TFT_CYAN, TFT_BLACK);
  tft.drawString("moss-box Wi-Fi setup", 160, 70);
  tft.setTextColor(TFT_WHITE, TFT_BLACK);
  tft.drawString(String("AP: ") + apSsid, 160, 105);
  tft.setTextColor(TFT_YELLOW, TFT_BLACK);
  tft.drawString("http://192.168.4.1", 160, 135);
  tft.setTextColor(TFT_LIGHTGREY, TFT_BLACK);
  tft.drawString("short press button to exit", 160, 170);
}
