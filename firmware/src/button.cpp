#include "button.h"
#include "config.h"
#include <Arduino.h>

static ButtonCb s_cb = nullptr;
static bool s_provision = false;
static int s_lastReading = HIGH;
static int s_stable = HIGH;
static unsigned long s_debounceMs = 0;
static unsigned long s_pressStartMs = 0;
static bool s_longSent = false;
static bool s_setupSent = false;
static int s_clicks = 0;
static unsigned long s_releaseMs = 0;
static bool s_provPressSent = false;

void buttonInit(ButtonCb cb) {
  s_cb = cb;
  pinMode(PIN_BTN, INPUT_PULLUP);
  s_stable = digitalRead(PIN_BTN);
  s_lastReading = s_stable;
}

void buttonSetProvisionMode(bool on) {
  s_provision = on;
  s_clicks = 0;
  s_longSent = false;
  s_setupSent = false;
  s_provPressSent = false;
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
      s_setupSent = false;
      s_provPressSent = false;
    } else {
      unsigned long held = millis() - s_pressStartMs;
      if (s_provision) {
        if (!s_provPressSent && held < BTN_LONG_PRESS_MS && s_cb) s_cb(BTN_EV_PROVISION_PRESS);
        s_provPressSent = true;
      } else if (!s_longSent && !s_setupSent && held < BTN_LONG_PRESS_MS) {
        s_clicks++;
        s_releaseMs = millis();
      }
    }
  }

  unsigned long held = millis() - s_pressStartMs;
  if (s_stable == LOW) {
    if (s_provision) {
      if (!s_provPressSent && held >= BTN_LONG_PRESS_MS && s_cb) {
        s_provPressSent = true;
        s_cb(BTN_EV_PROVISION_PRESS);
      }
    } else if (!s_setupSent && held >= BTN_SETUP_HOLD_MS) {
      s_setupSent = true;
      s_longSent = true;
      s_clicks = 0;
      if (s_cb) s_cb(BTN_EV_SETUP_HOLD);
    } else if (!s_longSent && !s_setupSent && held >= BTN_LONG_PRESS_MS) {
      s_longSent = true;
      s_clicks = 0;
      if (s_cb) s_cb(BTN_EV_LONG);
    }
  }

  if (!s_provision && s_clicks > 0 && s_stable == HIGH &&
      millis() - s_releaseMs >= BTN_DOUBLE_GAP_MS) {
    ButtonEvent ev = (s_clicks >= 2) ? BTN_EV_DOUBLE : BTN_EV_SINGLE;
    s_clicks = 0;
    if (s_cb) s_cb(ev);
  }
}
