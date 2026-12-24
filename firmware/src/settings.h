#pragma once
#include <stdint.h>

// 设备端设置（NVS 覆盖内置默认；网页可改，改完重启生效）
struct DevSettings {
  uint8_t rot;             // 屏幕旋转 0..3
  uint8_t invert;          // 屏幕反色 0/1
  uint8_t rgbOrder;        // 屏色彩序 0=RGB 1=BGR
  uint8_t ledGrb;          // 灯珠色序 1=GRB(默认) 0=RGB
  uint8_t ledBrightness;   // 灯珠亮度 1..255
};

void settingsDefaults(DevSettings *out);      // 内置出厂默认
bool settingsLoad(DevSettings *out);          // NVS 覆盖内置默认；无 NVS 返回 false
bool settingsSave(const DevSettings *s);      // 写 NVS
bool settingsResetToDefaults(DevSettings *out);  // 写回内置默认并返回
