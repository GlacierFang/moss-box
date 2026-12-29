#include "net.h"
#include "config.h"
#include <Arduino.h>
#include <string>
#include <WiFi.h>
#include <ArduinoWebsockets.h>

using namespace websockets;

static WebsocketsClient s_ws;
static uint8_t s_rx[FRAME_MAX_BYTES];
static volatile size_t s_rxLen = 0;
static String s_host;
static uint16_t s_port = DEFAULT_WS_PORT;
static unsigned long s_lastTryMs = 0;
static unsigned long s_backoffMs = WS_RETRY_MIN_MS;
static bool s_connected = false;
static bool s_handlersSet = false;
static void (*s_textCb)(const char *) = nullptr;

void netSetTextHandler(void (*cb)(const char *)) { s_textCb = cb; }

static void ensureHandlers() {
  if (s_handlersSet) return;
  s_handlersSet = true;
  // ★ 0.1.25：断线靠事件判定，不再拿 available() 当「是否在线」用。
  s_ws.onEvent([](WebsocketsEvent ev, String data) {
    (void)data;
    if (ev == WebsocketsEvent::ConnectionClosed) {
      s_connected = false;
      Serial.println("[net] ws closed");
    }
  });
  s_ws.onMessage([](WebsocketsMessage msg) {
    if (!msg.isBinary()) {
      if (s_textCb) s_textCb(msg.c_str());
      return;
    }
    const std::string &raw = msg.rawData();
    if (raw.size() < PROTO_HEADER_LEN || raw.size() > FRAME_MAX_BYTES) return;
    // 上一帧还没画完（等 ack）时，丢掉新帧：避免覆盖正在解码的帧导致撕裂
    if (s_rxLen > 0) {
      Serial.println("[net] drop frame (busy)");
      return;
    }
    memcpy(s_rx, raw.data(), raw.size());
    s_rxLen = raw.size();
  });
}

void netSetup(const char *host, uint16_t port) {
  ensureHandlers();
  netSetTarget(host, port);
  s_lastTryMs = 0;
  s_backoffMs = WS_RETRY_MIN_MS;
}

void netSetTarget(const char *host, uint16_t port) {
  s_host = host;
  s_port = port ? port : DEFAULT_WS_PORT;
}

bool netConnected() { return s_connected; }

const uint8_t *netFrameData() { return s_rx; }
size_t netFrameLen() { return s_rxLen; }
void netConsumeFrame() { s_rxLen = 0; }

void netClose() {
  if (s_connected) s_ws.close();
  s_connected = false;
  s_rxLen = 0;
}

void netMaintain() {
  if (s_host.length() == 0) return;
  if (WiFi.status() != WL_CONNECTED) { s_connected = false; return; }
  if (s_connected) {
    // ★ 0.1.25：必须**无条件 poll**。
    //   ArduinoWebsockets 0.5.4 的 available() 真实含义是
    //   「连接开着 且 收缓冲里有字节」（websockets_client.cpp）：
    //       bool updated = _connectionOpen && _client && _client->available();
    //   它不是「是否在线」。旧代码写成
    //       if (s_ws.available()) { s_ws.poll(); return; }  // ← 没有待读数据就不 poll
    //       s_connected = false;                           // ← 还把「暂时没数据」当成断线
    //   结果：poll() 几乎永远不被调用 → 服务器推的帧和 cfg 永远不处理 →
    //   设备不 ack → 屏幕不更新 → 后台改的旋转/反色/灯珠全都不生效。
    s_ws.poll();
    return;
  }
  unsigned long now = millis();
  if (now - s_lastTryMs < s_backoffMs) return;
  s_lastTryMs = now;
  if (s_ws.connect(s_host.c_str(), s_port, "/device")) {
    s_connected = true;
    s_backoffMs = WS_RETRY_MIN_MS;
    Serial.printf("[net] ws connected %s:%u/device\n", s_host.c_str(), s_port);
    // 握手：告诉服务端固件版本（老固件没有 ack，服务端会据此提示）
    char hello[64];
    snprintf(hello, sizeof(hello), "{\"event\":\"hello\",\"fw\":\"%s\"}", FW_VERSION);
    s_ws.send(hello);
  } else {
    s_backoffMs = s_backoffMs * 2;
    if (s_backoffMs > WS_RETRY_MAX_MS) s_backoffMs = WS_RETRY_MAX_MS;
  }
}

bool netSendText(const char *text) {
  if (!s_connected || !text) return false;
  s_ws.send(text);
  return true;
}
