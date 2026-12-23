#pragma once
#include <stdint.h>

void ledsInit();
void ledsSet(const uint8_t rgb[18]);  // 6 x [R,G,B]
void ledsOff();
