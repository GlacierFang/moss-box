#include "button.h"
#include "config.h"
#include <Arduino.h>

// 0.1.22：按键只剩「上报单击/双击/长按给服务端」这一件事。
// 长按 5s 进配网、配网模式下的按键分发都已删除（自用设备，配网只由「NVS 空 / 15s 连不上」触发）。
static ButtonCb s_cb = nullptr;
static int s_lastReading = HIGH;
static int s_stable = HIGH;
static unsigned long s_debounceMs = 0;
static unsigned long s_pressStartMs = 0;
static bool s_longSent = false;
static int s_clicks = 0;
static unsigned long s_releaseMs = 0;

void buttonInit(ButtonCb cb) {
  s_cb = cb;
  pinMode(PIN_BTN, INPUT_PULLUP);
  s_stable = digitalRead(PIN_BTN);
  s_lastReading = s_stable;
}

void buttonPoll() {
  int reading = digitalRead(PIN_BTN);
  if (reading != s_lastReading) {
    s_debounceMs = millis();
    s_lastReading = reading;
  }
  if (millis() - s_debounceMs <= BTN_DEBOUNCE_MS) return;
  if (reading != s_stable) {
    s_stable = reading;
    if (s_stable == LOW) {
      s_pressStartMs = millis();
      s_longSent = false;
    } else {
      unsigned long held = millis() - s_pressStartMs;
      if (!s_longSent && held < BTN_LONG_PRESS_MS) {
        s_clicks++;
        s_releaseMs = millis();
      }
    }
  }

  unsigned long held = millis() - s_pressStartMs;
  if (s_stable == LOW && !s_longSent && held >= BTN_LONG_PRESS_MS) {
    s_longSent = true;
    s_clicks = 0;
    if (s_cb) s_cb(BTN_EV_LONG);
  }

  if (s_clicks > 0 && s_stable == HIGH &&
      millis() - s_releaseMs >= BTN_DOUBLE_GAP_MS) {
    ButtonEvent ev = (s_clicks >= 2) ? BTN_EV_DOUBLE : BTN_EV_SINGLE;
    s_clicks = 0;
    if (s_cb) s_cb(ev);
  }
}

bool buttonHeldAtLeast(uint32_t ms) {
  if (s_stable != LOW) return false;
  return (millis() - s_pressStartMs) >= ms;
}
