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

// 当前按键是否已经按住 >= ms（用于「长按 5s 进配网」这类持续按住判定）
bool buttonHeldAtLeast(uint32_t ms);
