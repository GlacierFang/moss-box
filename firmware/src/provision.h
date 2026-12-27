#pragma once
#include <stdint.h>
#include <stddef.h>

struct ProvCreds {
  char ssid[33];
  char pass[65];
  char host[64];
  uint16_t port;
};

// 读 NVS 凭据；成功且 ssid 非空返回 true
bool provLoad(ProvCreds *out);
void provSave(const char *ssid, const char *pass, const char *host, uint16_t port);
// "moss-box-setup-<MAC 后 4 位 hex>"
void provFormatApSsid(char *buf, size_t n);
// 起 AP（不阻塞）：返回 true 表示 softAP 成功
// ★ 起 AP 与写屏幕必须分开：**先开热点再画屏**，否则画屏卡住 = 热点根本不存在
bool provStart(const char *apSsid);
// 配网页阻塞循环（起 AP 后调用），直到“保存(重启)”或按键请求退出
void provLoop();
// 起 AP + 阻塞循环（一步到位）
void provRun(const char *apSsid);
// 配网模式下请求退出（由按键回调调用）
void provisionRequestExit();
bool provisionExitRequested();
