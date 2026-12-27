#pragma once
#include <stdint.h>
#include "settings.h"

void ledsInit(const DevSettings &s);
void ledsSet(const uint8_t rgb[18]);  // 6 x [R,G,B]
void ledsOff();
void ledsApplyConfig(bool grb, uint8_t brightness);  // 运行时改 灯珠色序/亮度
