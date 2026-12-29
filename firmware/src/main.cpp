#include <Arduino.h>
#include <WiFi.h>
#include <esp_task_wdt.h>
#include <esp_wifi.h>

#include "config.h"
#include "display.h"
#include "leds.h"
#include "button.h"
#include "provision.h"
#include "net.h"
#include "settings.h"

static ProvCreds s_creds;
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

// 0.1.22 CONNECTING：纯 STA，单次 begin + 15 秒硬超时，不循环重试。
// 连上 → true；超时 → false（调用方进 PROVISIONING）。开关热点是配网状态的事，
// 这里在进去之前已经 WiFi.mode(WIFI_STA) 清干净了。
static bool wifiConnectOnce(const ProvCreds &c) {
  if (c.ssid[0] == 0) return false;
  char l1[64];
  snprintf(l1, sizeof(l1), "%s", c.ssid);
  Serial.printf("[wifi] cred ssid=\"%s\" passlen=%u host=%s:%u\n", c.ssid, (unsigned)strlen(c.pass), c.host, (unsigned)c.port);
  displayShowStatus("Wi-Fi", l1, "connecting...", nullptr, 200);
  WiFi.mode(WIFI_STA);  // 先起 STA 接口（纯 STA：全过程不碰 AP，也没有热点）
  WiFi.disconnect(true);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(false);
  WiFi.begin(c.ssid, c.pass);
  Serial.println("[wifi] connecting (15s timeout)");
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < STA_CONNECT_TIMEOUT_MS) {
    delay(100);
    wdtFeed();
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.printf("[wifi] connected ip=%s\n", WiFi.localIP().toString().c_str());
    displayShowStatus("Wi-Fi OK", WiFi.localIP().toString().c_str(), nullptr, nullptr, 200);
    return true;
  }
  Serial.printf("[wifi] connect timeout status=%d rssi=%d\n", (int)WiFi.status(), (int)WiFi.RSSI());
  displayShowStatus("Wi-Fi FAIL", l1, "enter setup", nullptr, 200);
  return false;
}

// 0.1.22 PROVISIONING：独占。provRun() 不返回（保存后 ESP.restart()）。
static void enterProvision() {
  netClose();
  ledsOff();
  char ap[48];
  provFormatApSsid(ap, sizeof(ap));
  provRun(ap);  // 阻塞：保存后 reboot，不再返回
}

static void onButton(ButtonEvent ev) {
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
  // ★ 关键：不要把 Wi-Fi 配置存进 flash（NVS）。
  //   esp_wifi 启动时会自动去连「flash 里存的 AP」→ STA 换信道 →
  //   SoftAP 信标被打断 → 手机根本搜不到配网热点（0.1.14/0.1.16 的真正根因）。
  //   我们自己的 SSID/密码存在 Preferences 的 mossbox 命名空间里，
  //   每次上电用 WiFi.begin() 显式连接，所以关掉 flash 存储没有任何副作用。
  //   （必须在第一次 WiFi.mode() 之前调用，wifiLowLevelInit 会读这个标志）
  WiFi.persistent(false);
  wdtInit();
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

  // ★ 0.1.22 状态机：开机只判断一次。
  //   NVS 有凭据 → CONNECTING（纯 STA，硬超时 15s）：连上 → RUNNING；超时 → PROVISIONING
  //   NVS 为空   → PROVISIONING
  //   没有「开机先开热点」、没有「后台 STA 重试」、没有「长按进配网」。
  // 上电后先等 1.5s 让 3.3V 稳住（刚上电 Wi-Fi 发射容易把电压拉下去）。
  delay(1500);
  wdtFeed();

  bool haveCreds = provLoad(&s_creds);
  bool online = false;
  if (haveCreds) {
    online = wifiConnectOnce(s_creds);
  } else {
    Serial.println("[boot] no wifi creds in NVS -> provisioning");
  }
  if (!online) {
    enterProvision();  // 阻塞，不返回
  }
  netSetup(s_creds.host, s_creds.port);
  showServerConnecting();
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
