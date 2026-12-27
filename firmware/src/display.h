#pragma once
#include <stdint.h>
#include <stddef.h>
#include "settings.h"

void displayInit(const DevSettings &s);
void displayShowJpeg(const uint8_t *data, size_t len);
void displaySetBacklight(uint8_t level);       // 0..255
void displayFillBlack();

// 状态屏：任一时刻让屏上说清楚设备在干什么（英文 ASCII，Font0）
void displayShowStatus(const char *title, const char *l1, const char *l2, const char *l3, uint8_t backlight);
void displayShowBoot(const DevSettings &s);          // 开机自检：版本 + 参数摘要 + 三色条
void displayApplyRuntime(const DevSettings &s);      // 运行时改 旋转/反色/色彩序（后台下发，不重启）
int displayWidth();
int displayHeight();
void displayShowProvision(const char *apSsid, int clients);
