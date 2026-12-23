#pragma once
#include <stdint.h>

enum ButtonEvent : uint8_t {
  BTN_EV_SINGLE = 0,
  BTN_EV_DOUBLE = 1,
  BTN_EV_LONG = 2,
  BTN_EV_SETUP_HOLD = 3,    // 按住 >= 5s
  BTN_EV_PROVISION_PRESS = 4 // 配网模式下短按
};

typedef void (*ButtonCb)(ButtonEvent ev);

void buttonInit(ButtonCb cb);
void buttonPoll();
void buttonSetProvisionMode(bool on);
