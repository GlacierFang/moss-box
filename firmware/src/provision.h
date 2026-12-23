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
// 进入配网：开 AP + DNS + HTTP 配网页，阻塞直到“保存(重启)”或按键请求退出
void provRun(const char *apSsid);
// 配网模式下请求退出（由按键回调调用）
void provisionRequestExit();
bool provisionExitRequested();
