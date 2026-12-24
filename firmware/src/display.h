#pragma once
#include <stdint.h>
#include <stddef.h>
#include "settings.h"

void displayInit(const DevSettings &s);
void displayShowJpeg(const uint8_t *data, size_t len);
void displaySetBacklight(uint8_t level);       // 0..255
void displayShowProvision(const char *apSsid); // 配网时的屏幕提示
void displayFillBlack();
