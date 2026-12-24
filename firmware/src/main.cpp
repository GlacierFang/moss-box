#include <Arduino.h>
#include <WiFi.h>
#include <esp_task_wdt.h>

#include "config.h"
#include "display.h"
#include "leds.h"
#include "button.h"
#include "provision.h"
#include "net.h"

static ProvCreds s_creds;
static volatile bool s_provMode = false;

static void wdtInit() {
  // 保持 IDF 默认 TWDT（监控 idle 任务）；不把 loop 任务挂进 TWDT ——
  // Wi-Fi/WS 连接是阻塞调用，挂进去会在弱网时被看门狗误杀。
  // 主循环里仍定期喂狗，避免日后开启 loop 监控时被卡住。
}
static inline void wdtFeed() {
  esp_task_wdt_reset();
}

static bool wifiConnect(const ProvCreds &c) {
  if (c.ssid[0] == 0) return false;
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  WiFi.begin(c.ssid, c.pass);
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < STA_CONNECT_TIMEOUT_MS) {
    delay(100);
    wdtFeed();
  }
  for (int i = 0; i < STA_RETRY_COUNT && WiFi.status() != WL_CONNECTED; i++) {
    delay(STA_RETRY_GAP_MS);
    wdtFeed();
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[wifi] connected ip=%s\n", WiFi.localIP().toString().c_str());
    return true;
  }
  Serial.println("[wifi] connect failed");
  return false;
}

static void enterProvision() {
  Serial.println("[prov] enter setup mode");
  s_provMode = true;
  buttonSetProvisionMode(true);
  netClose();
  ledsOff();
  for (;;) {
    char ap[48];
    provFormatApSsid(ap, sizeof(ap));
    Serial.printf("[prov] AP=%s\n", ap);
    displayShowProvision(ap);
    provRun(ap);  // 阻塞：保存后设备重启；按键短按则返回
    displaySetBacklight(0);
    displayFillBlack();
    ledsOff();
    bool have = provLoad(&s_creds);
    if (have && wifiConnect(s_creds)) break;
    Serial.println("[prov] creds missing or connect failed, stay in setup");
  }
  s_provMode = false;
  buttonSetProvisionMode(false);
  displaySetBacklight(0);
  displayFillBlack();
  netSetTarget(s_creds.host, s_creds.port);
}

static void onButton(ButtonEvent ev) {
  if (s_provMode) {
    if (ev == BTN_EV_PROVISION_PRESS) provisionRequestExit();
    return;
  }
  if (ev == BTN_EV_SETUP_HOLD) {
    enterProvision();
    return;
  }
  const char *act = (ev == BTN_EV_SINGLE) ? "single_click"
                    : (ev == BTN_EV_DOUBLE) ? "double_click"
                                            : "long_press";
  char msg[96];
  snprintf(msg, sizeof(msg), "{\"event\":\"button\",\"action\":\"%s\"}", act);
  bool ok = netSendText(msg);
  Serial.printf("[btn] %s sent=%d\n", act, ok ? 1 : 0);
}

static void processPendingFrame() {
  size_t len = netFrameLen();
  if (len < PROTO_HEADER_LEN) return;
  const uint8_t *d = netFrameData();
  displaySetBacklight(d[0]);
  ledsSet(d + 1);
  if (len > PROTO_HEADER_LEN) {
    const uint8_t *jp = d + PROTO_HEADER_LEN;
    size_t jl = len - PROTO_HEADER_LEN;
    if (jl > 4 && jp[0] == 0xFF && jp[1] == 0xD8 && jp[jl - 2] == 0xFF && jp[jl - 1] == 0xD9) {
      displayShowJpeg(jp, jl);
    }
  }
  netConsumeFrame();
  // 背压：画完才 ack，服务端在此之前不再发下一帧（服务端丢旧帧、只保留最新）
  netSendText("{\"event\":\"ack\"}");
}

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.printf("\n[moss-box] fw %s\n", FW_VERSION);
  wdtInit();
  buttonInit(onButton);
  displayInit();
  ledsInit();

  if (provLoad(&s_creds) && wifiConnect(s_creds)) {
    netSetup(s_creds.host, s_creds.port);
  } else {
    enterProvision();
    netSetup(s_creds.host, s_creds.port);
  }
}

void loop() {
  wdtFeed();
  buttonPoll();
  netMaintain();
  processPendingFrame();
  delay(1);
}
