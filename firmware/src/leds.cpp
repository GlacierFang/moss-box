#include "leds.h"
#include "config.h"
#include "settings.h"
#include <Adafruit_NeoPixel.h>

static Adafruit_NeoPixel strip(LED_COUNT, PIN_LED, NEO_GRB + NEO_KHZ800);
static uint8_t last[18];
static bool inited = false;
static bool ledGrb = true;   // true=GRB（默认），false=RGB

void ledsInit(const DevSettings &s) {
  ledGrb = (s.ledGrb != 0);
  strip.begin();
  strip.setBrightness(s.ledBrightness ? s.ledBrightness : 1);
  strip.clear();
  strip.show();
  for (int i = 0; i < 18; i++) last[i] = 0;
  inited = true;
}

void ledsSet(const uint8_t rgb[18]) {
  if (!inited || !rgb) return;
  bool changed = false;
  for (int i = 0; i < 18; i++) {
    if (last[i] != rgb[i]) { changed = true; break; }
  }
  if (!changed) return;
  for (int i = 0; i < LED_COUNT; i++) {
    uint8_t r = rgb[i * 3], g = rgb[i * 3 + 1], b = rgb[i * 3 + 2];
    // 灯珠固定按 GRB 声明：RGB 灯珠时交换 R/B 再写
    if (ledGrb) strip.setPixelColor(i, r, g, b);
    else        strip.setPixelColor(i, g, r, b);
    last[i * 3] = r;
    last[i * 3 + 1] = g;
    last[i * 3 + 2] = b;
  }
  strip.show();
}

// 运行时改灯珠色序/亮度（后台下发）
void ledsApplyConfig(bool grb, uint8_t brightness) {
  ledGrb = grb;
  strip.setBrightness(brightness ? brightness : 1);
  strip.show();
}

void ledsOff() {
  uint8_t z[18] = {0};
  ledsSet(z);
}
