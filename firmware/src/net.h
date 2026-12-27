#pragma once
#include <stdint.h>
#include <stddef.h>

void netSetup(const char *host, uint16_t port);
void netSetTarget(const char *host, uint16_t port);
void netMaintain();          // 连接/重连 + 收帧（loop 里反复调）
bool netSendText(const char *text);
bool netConnected();
// 待处理帧（19B 头 + JPEG）；处理完调用 netConsumeFrame()
const uint8_t *netFrameData();
size_t netFrameLen();
void netConsumeFrame();
void netClose();
void netSetTextHandler(void (*cb)(const char *));   // 服务端文本消息（cfg 等）
