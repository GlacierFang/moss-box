#pragma once
#include <stdint.h>
#include "settings.h"

void ledsInit(const DevSettings &s);
void ledsSet(const uint8_t rgb[18]);  // 6 x [R,G,B]
void ledsOff();
