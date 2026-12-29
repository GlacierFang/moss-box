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
// 起配网热点（不阻塞，在 setup() 里自检之后、连 Wi-Fi 之前调用）：
// 开机第一秒就能搜到 moss-box-setup-XXXX。热点先开、STA 再去连已存 Wi-Fi；
// 连上之后由调用方调 provStop() 关掉。
void provStartAp(const char *apSsid);
// 开配网页 HTTP+DNS 服务（热点已开着也行；热点没开会自动 provStartAp）
bool provStartService(const char *apSsid);
// 停配网服务 + 关 SoftAP（配网结束、连上 Wi-Fi 后调用）
void provStop();
// 配网页阻塞循环（起 AP 后调用），直到“保存(重启)”或按键请求退出
void provLoop();
// 起 AP + 阻塞循环（一步到位）
void provRun(const char *apSsid);
// 配网模式下请求退出（由按键回调调用）
void provisionRequestExit();
bool provisionExitRequested();
