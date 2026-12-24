#include "settings.h"
#include "config.h"
#include <Arduino.h>
#include <Preferences.h>

static Preferences s_prefs;

void settingsDefaults(DevSettings *out) {
  out->rot = DISP_ROTATION;
  out->invert = DISP_INVERT ? 1 : 0;
  out->rgbOrder = DISP_RGB_ORDER ? 1 : 0;
  out->ledGrb = LED_ORDER_GRB ? 1 : 0;
  out->ledBrightness = LED_BRIGHTNESS;
}

bool settingsLoad(DevSettings *out) {
  settingsDefaults(out);
  s_prefs.begin("mossbox", true);
  out->rot = s_prefs.getUChar("srot", out->rot);
  out->invert = s_prefs.getUChar("sinv", out->invert);
  out->rgbOrder = s_prefs.getUChar("srgb", out->rgbOrder);
  out->ledGrb = s_prefs.getUChar("sledord", out->ledGrb);
  out->ledBrightness = s_prefs.getUChar("sledbrt", out->ledBrightness);
  s_prefs.end();
  if (out->rot > 3) out->rot = DISP_ROTATION;
  if (out->ledBrightness < 1) out->ledBrightness = 1;
  return true;
}

bool settingsSave(const DevSettings *s) {
  s_prefs.begin("mossbox", false);
  s_prefs.putUChar("srot", s->rot);
  s_prefs.putUChar("sinv", s->invert);
  s_prefs.putUChar("srgb", s->rgbOrder);
  s_prefs.putUChar("sledord", s->ledGrb);
  s_prefs.putUChar("sledbrt", s->ledBrightness);
  s_prefs.end();
  return true;
}

bool settingsResetToDefaults(DevSettings *out) {
  settingsDefaults(out);
  return settingsSave(out);
}
