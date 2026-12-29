#pragma once
#include <stdint.h>
#include <stddef.h>

// moss-box 配网模块（0.1.22 重写版，对齐 0.1.22 状态机）
//
// 对外只有三件事：
//   1) NVS 凭据读写        provLoad / provSave
//   2) 配网模式（独占）     provRun(apSsid) —— 开机进配网 / CONNECTING 超时进配网都调它；
//                         由它自己起 AP + DNS + HTTP，配网保存写 NVS 后 ESP.restart()，不返回
//   3) 热点名字             provFormatApSsid
//
// 以前的 provStartAp / provStartService / provStop / provLoop / provisionRequestExit 等
// 已全部删除：不再有「开机先开热点 + 后台 STA 重试」的双套逻辑，也不再有按键退出配网。

struct ProvCreds {
  char ssid[33];
  char pass[65];
  char host[64];
  uint16_t port;
};

// 读 NVS 凭据；成功且 ssid 非空返回 true
bool provLoad(ProvCreds *out);
void provSave(const char *ssid, const char *pass, const char *host, uint16_t port);
// 清除 Wi-Fi 凭据（长按 5s 重新配网时用）
void provClear();
// 上次联网失败的原因（写进 NVS，配网页可见 —— 不用看串口）
void provSetLastFail(const char *msg);
void provGetLastFail(char *buf, size_t n);
// "moss-box-setup-<MAC 后 4 位 hex>"
void provFormatApSsid(char *buf, size_t n);
// 进配网模式（独占、阻塞，直到保存后重启）：起 AP + DNS + HTTP，循环处理配网页与扫描。
// 进入前会 WiFi.disconnect(true) + WiFi.mode(WIFI_AP_STA)，之后不再动 WiFi.mode()。
void provRun(const char *apSsid);
