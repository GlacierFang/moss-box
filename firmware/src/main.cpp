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
static volatile bool s_provMode = false;
static volatile bool s_startup = false;       // 还在 setup() 里：按键只记请求，不直接动作
static volatile bool s_setupHoldReq = false;  // 启动阶段收到「长按 5 秒」请求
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

static bool wifiConnect(const ProvCreds &c) {
  if (c.ssid[0] == 0) return false;
  char l1[64];
  snprintf(l1, sizeof(l1), "%s", c.ssid);
  Serial.printf("[wifi] cred ssid=\"%s\" passlen=%u host=%s:%u\n", c.ssid, (unsigned)strlen(c.pass), c.host, (unsigned)c.port);
  displayShowStatus("Wi-Fi", l1, "connecting...", nullptr, 200);
  // ★ 开机时已开了配网热点（provStartAp）：这里不能用 WiFi.mode(WIFI_STA)，
  //   那会把 AP 关掉 → 热点消失。用 AP_STA 保住热点，连上 WiFi 后由 provStop() 关。
  WiFi.mode(WIFI_AP_STA);
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(true);
  // ★ 以前这里是「begin 一次 + 死等 30×2s」，根本不是重试（core 对 AUTH_FAIL 也不会自己重连）
  //   → 一次失败就 69s 后放弃 → 永远卡在配网。现在每轮真的重发 begin。
  const int attempts = 3;
  for (int attempt = 1; attempt <= attempts; attempt++) {
    Serial.printf("[wifi] attempt %d/%d\n", attempt, attempts);
    // 每次重试前先中止上一次连接尝试：WiFi.disconnect() 在「没连上」时是空操作
    //（Arduino 源码：connected() 为假就直接返回），驱动会卡在 connecting，
    //  下一轮 begin() 会被拒（"wifi:sta is connecting, cannot set config"）。
    // esp_wifi_disconnect() 在任何状态下都能中止，所以直接用它。
    esp_wifi_disconnect();
    delay(50);
    WiFi.begin(c.ssid, c.pass);
    unsigned long t0 = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - t0 < STA_CONNECT_TIMEOUT_MS) {
      delay(100);
      buttonPoll();   // 启动阶段也要看得见按键（长按 5 秒 -> 走配网）
      if (s_setupHoldReq) {           // 用户要进配网 -> 别在这儿死等
        Serial.println("[wifi] setup requested by button, abort connect");
        return false;
      }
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
    // ★ 热点在 setup() 里就已经开着（provStartAp）；这里确保配网服务起来，
    //   热点若没开则由 provStartService 自动重开。
    provStartService(ap);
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
  // 连上 Wi-Fi 了 → 关掉开机时临时开的配网热点
  provStop();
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
    if (s_startup) {
      // 还在 setup() 里（可能正卡在 Wi-Fi 连接/重试）：只记下请求，
      // 由主流程在外面处理，避免在 wifiConnect() 里重入 enterProvision()。
      s_setupHoldReq = true;
      return;
    }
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
  s_startup = true;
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

  // ★ 上电后先把配网热点开起来（0.1.20）：
  //   刷完机/断电重启后，热点第 1 秒就存在，手机随时能搜到并配网；
  //   连 Wi-Fi 在热点后面进行，连上之后再调用 provStop() 把热点关掉。
  //   （0.1.19 是「先花 30~70s 连 Wi-Fi 失败才开热点」，刷完机开机那会儿根本搜不到）
  {
    char ap[48];
    provFormatApSsid(ap, sizeof(ap));
    provStartAp(ap);
  }

  // ★ 上电后先等 1.5s 让 3.3V 稳住：刚上电时电压跌落 + Wi-Fi 发射冲击，
  //   第一轮 begin() 很容易连不上（实测 status=6 / rssi=-65 但拿不到 IP）。
  delay(1500);
  wdtFeed();

  bool haveCreds = provLoad(&s_creds);
  bool online = false;
  if (haveCreds && wifiConnect(s_creds)) {
    online = true;
  } else if (haveCreds) {
    // ★ 再给一轮机会（路由器可能刚重启/信号弱）。
    //   这一轮有上限：最多再等 STA_OUTER_GAP_MS，然后一定进配网 ——
    //   绝不能像 0.1.18 那样「后台重试近一小时且始终不开热点」，
    //   那样手机根本搜不到配网热点（连不上的设备等于变砖）。
    Serial.println("[wifi] connect failed -> one more round, then setup mode");
    displayShowStatus("Wi-Fi", s_creds.ssid, "retry 2/2", nullptr, 200);
    unsigned long t0 = millis();
    while (millis() - t0 < STA_OUTER_GAP_MS) {
      buttonPoll();
      if (s_setupHoldReq) break;        // 用户长按要进配网
      delay(50);
      wdtFeed();
    }
    if (!s_setupHoldReq && wifiConnect(s_creds)) online = true;
  }
  if (!online) {
    // 没配过网（或者连不上）：进配网模式。
    // 配网期间热点一定会开（setup 里已经 provStartAp），手机能连上、能扫 WiFi、能保存。
    s_startup = false;
    s_setupHoldReq = false;
    enterProvision();
  } else {
    // 连上 Wi-Fi 了 → 关掉开机时临时开的配网热点
    provStop();
  }
  netSetup(s_creds.host, s_creds.port);
  showServerConnecting();
  s_startup = false;
  s_setupHoldReq = false;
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
