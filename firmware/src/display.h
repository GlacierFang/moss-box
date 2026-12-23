#pragma once
#include <stdint.h>
#include <stddef.h>

void displayInit();
void displayShowJpeg(const uint8_t *data, size_t len);
void displaySetBacklight(uint8_t level);       // 0..255
void displayShowProvision(const char *apSsid); // 配网时的屏幕提示
void displayFillBlack();
