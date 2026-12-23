#include "leds.h"
#include "config.h"
#include <Adafruit_NeoPixel.h>

static Adafruit_NeoPixel strip(LED_COUNT, PIN_LED, NEO_GRB + NEO_KHZ800);
static uint8_t last[18];
static bool inited = false;

void ledsInit() {
  strip.begin();
  strip.setBrightness(LED_BRIGHTNESS);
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
    strip.setPixelColor(i, rgb[i * 3], rgb[i * 3 + 1], rgb[i * 3 + 2]);
    last[i * 3] = rgb[i * 3];
    last[i * 3 + 1] = rgb[i * 3 + 1];
    last[i * 3 + 2] = rgb[i * 3 + 2];
  }
  strip.show();
}

void ledsOff() {
  uint8_t z[18] = {0};
  ledsSet(z);
}
