#include <Arduino.h>
#include <WiFi.h>
#include <esp_task_wdt.h>

#include "config.h"
#include "display.h"
#include "leds.h"
#include "button.h"
#include "provision.h"
#include "net.h"
#include "settings.h"

static ProvCreds s_creds;
static volatile bool s_provMode = false;
static DevSettings s_settings;

static void wdtInit() {
  // 显式配置 TWDT：15s 超时 + 订阅 loop 任务（Wi-Fi 阻塞期间主循环里会喂狗）。
  // idle_core_mask = 0 → 不监控 idle 任务，避免网络等待时被误复位。
  esp_task_wdt_config_t cfg = {
    .timeout_ms = 15000,
    .idle_core_mask = 0,
    .trigger_panic = true,
  };
  if (esp_task_wdt_init(&cfg) != ESP_OK) {
    // Arduino core 已经初始化过 TWDT（默认 5s）：改成 15s，别让 WiFi 扫描/配网把 loop 打崩
    esp_task_wdt_reconfigure(&cfg);
  }
  esp_task_wdt_add(NULL);
}
static inline void wdtFeed() {
  esp_task_wdt_reset();
}

// WiFi 事件：把断开原因码打出来（2=AUTH_EXPIRE 15=4-way 握手超时 201=NO_AP_FOUND 202=AUTH_FAIL …）
static void wifiEventCb(arduino_event_id_t ev, arduino_event_info_t info) {
  if (ev == ARDUINO_EVENT_WIFI_STA_DISCONNECTED) {
    Serial.printf("[wifi] DISCONNECTED reason=%u\n", (unsigned)info.wifi_sta_disconnected.reason);
  } else if (ev == ARDUINO_EVENT_WIFI_STA_CONNECTED) {
    Serial.println("[wifi] associated, waiting for IP");
  } else if (ev == ARDUINO_EVENT_WIFI_STA_GOT_IP) {
    Serial.println("[wifi] got IP");
  }
}

static bool wifiConnect(const ProvCreds &c) {
  if (c.ssid[0] == 0) return false;
  char l1[64];
  snprintf(l1, sizeof(l1), "%s", c.ssid);
  Serial.printf("[wifi] cred ssid=\"%s\" passlen=%u host=%s:%u\n", c.ssid, (unsigned)strlen(c.pass), c.host, (unsigned)c.port);
  displayShowStatus("Wi-Fi", l1, "connecting...", nullptr, 200);
  WiFi.mode(WIFI_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  // ★ 以前这里是「begin 一次 + 死等 30×2s」，根本不是重试（core 对 AUTH_FAIL 也不会自己重连）
  //   → 一次失败就 69s 后放弃 → 永远卡在配网。现在每轮真的重发 begin。
  const int attempts = 6;
  for (int attempt = 1; attempt <= attempts; attempt++) {
    Serial.printf("[wifi] attempt %d/%d\n", attempt, attempts);
    WiFi.begin(c.ssid, c.pass);
    unsigned long t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < STA_CONNECT_TIMEOUT_MS) {
      delay(100);
      wdtFeed();
    }
    if (WiFi.status() == WL_CONNECTED) break;
    Serial.printf("[wifi] attempt %d failed status=%d\n", attempt, (int)WiFi.status());
    delay(500);
    wdtFeed();
  }
  Serial.printf("[wifi] status after retries=%d rssi=%d\n", (int)WiFi.status(), (int)WiFi.RSSI());
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[wifi] connected ip=%s\n", WiFi.localIP().toString().c_str());
    displayShowStatus("Wi-Fi OK", WiFi.localIP().toString().c_str(), nullptr, nullptr, 200);
    return true;
  }
  Serial.println("[wifi] connect failed");
  // 诊断：扫描一次，看能不能看到目标 SSID 以及附近都有谁
  {
    int n = WiFi.scanNetworks(true, false);
    uint32_t ts = millis();
    while (n == WIFI_SCAN_RUNNING && millis() - ts < 8000) { wdtFeed(); delay(30); n = WiFi.scanComplete(); }
    Serial.printf("[wifi] scan n=%d\n", n);
    for (int i = 0; i < n && i < 12; i++) {
      Serial.printf("[scan] %s rssi=%d enc=%d%s\n", WiFi.SSID(i).c_str(), (int)WiFi.RSSI(i), (int)WiFi.encryptionType(i),
                    WiFi.SSID(i) == c.ssid ? "  <== target" : "");
    }
    WiFi.scanDelete();
  }
  displayShowStatus("Wi-Fi FAIL", l1, "back to setup", nullptr, 200);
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
    // ★ 先开热点，再往屏幕上写字 —— 画屏不该挡着热点（曾经卡在这里 → 手机搜不到）
    provStart(ap);
    displayShowProvision(ap, (int)WiFi.softAPgetStationNum());
    Serial.println("[prov] screen ok");
    provLoop();  // 阻塞：保存后设备重启；按键短按则返回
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

static void showServerConnecting();

// ---- 后台下发的设备设置（文本 JSON）：{"type":"cfg","rot":1,"inv":0,"rgb":0,"ledord":"GRB","ledbrt":200} ----
static int cfgInt(const char *js, const char *key, int def) {
  char pat[24];
  snprintf(pat, sizeof(pat), "\"%s\":", key);
  const char *p = strstr(js, pat);
  if (!p) return def;
  p += strlen(pat);
  while (*p == ' ') p++;
  if (*p != '-' && (*p < '0' || *p > '9')) return def;
  return atoi(p);
}

static void onCfgText(const char *js) {
  if (!js || !strstr(js, "\"cfg\"")) return;
  Serial.printf("[cfg] %s\n", js);
  DevSettings s = s_settings;
  s.rot = (uint8_t)constrain(cfgInt(js, "rot", s.rot), 0, 3);
  s.invert = cfgInt(js, "inv", s.invert) ? 1 : 0;
  s.rgbOrder = cfgInt(js, "rgb", s.rgbOrder) ? 1 : 0;
  s.ledBrightness = (uint8_t)constrain(cfgInt(js, "ledbrt", s.ledBrightness), 1, 255);
  const char *lo = strstr(js, "\"ledord\"");
  if (lo) {
    const char *q = strchr(lo, ':');
    if (q) {
      q++;
      while (*q == ' ') q++;
      if (*q == '"') { q++; s.ledGrb = (q[0] == 'G') ? 1 : 0; }
    }
  }
  s_settings = s;
  settingsSave(&s);
  displayApplyRuntime(s);
  ledsApplyConfig(s.ledGrb != 0, s.ledBrightness);
  Serial.printf("[cfg] applied rot=%d inv=%d rgb=%d led=%s brt=%d w=%d h=%d\n",
                (int)s.rot, (int)s.invert, (int)s.rgbOrder,
                s.ledGrb ? "GRB" : "RGB", (int)s.ledBrightness,
                displayWidth(), displayHeight());
}

void setup() {
  Serial.begin(115200);
  delay(100);
  Serial.printf("\n[moss-box] fw %s\n", FW_VERSION);
  wdtInit();
  WiFi.onEvent(wifiEventCb);
  netSetTextHandler(onCfgText);
  buttonInit(onButton);
  settingsLoad(&s_settings);
  displayInit(s_settings);
  ledsInit(s_settings);

#if SELFTEST_ON_BOOT
  // 上电自检：屏 = 版本 + 参数摘要 + 三色条；灯带依次 红/绿/蓝 各 1 秒
  displayShowBoot(s_settings);
  {
    const uint8_t cols[3][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
    const char *names[3] = {"red", "green", "blue"};
    for (int c = 0; c < 3; c++) {
      uint8_t rgb[18];
      for (int i = 0; i < 6; i++) {
        rgb[i * 3] = cols[c][0];
        rgb[i * 3 + 1] = cols[c][1];
        rgb[i * 3 + 2] = cols[c][2];
      }
      ledsSet(rgb);
      Serial.printf("[selftest] leds %s\n", names[c]);
      unsigned long t0 = millis();
      while (millis() - t0 < 1000) { wdtFeed(); delay(10); }
    }
  }
  displaySetBacklight(0);
  displayFillBlack();
  ledsOff();
  Serial.println("[selftest] done");
#endif

  if (provLoad(&s_creds) && wifiConnect(s_creds)) {
    netSetup(s_creds.host, s_creds.port);
    showServerConnecting();
  } else {
    enterProvision();
    netSetup(s_creds.host, s_creds.port);
    showServerConnecting();
  }
}

static void showServerConnecting() {
  char l2[96];
  snprintf(l2, sizeof(l2), "%s:%u", s_creds.host, (unsigned)s_creds.port);
  displayShowStatus("server", l2, "connecting...", nullptr, 200);
}

void loop() {
  wdtFeed();
  buttonPoll();
  netMaintain();
  processPendingFrame();
  static bool s_srvUp = false;
  bool up = netConnected();
  if (up != s_srvUp) {
    s_srvUp = up;
    if (up) displayShowStatus("server OK", "waiting for frames", nullptr, nullptr, 200);
    else showServerConnecting();
  }
  delay(1);
}
