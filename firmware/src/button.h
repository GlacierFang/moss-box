#pragma once
#include <stdint.h>

enum ButtonEvent : uint8_t {
  BTN_EV_SINGLE = 0,
  BTN_EV_DOUBLE = 1,
  BTN_EV_LONG = 2
};

typedef void (*ButtonCb)(ButtonEvent ev);

void buttonInit(ButtonCb cb);
void buttonPoll();
