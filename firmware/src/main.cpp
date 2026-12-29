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
static unsigned long s_lastWifiOkMs = 0;

static void enterProvision();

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

// 0.1.23 CONNECTING：**连接失败不再等于「要重新配网」**。
//
// 0.1.22 的病根：单次 begin + 15 秒硬超时，超时直接进配网，而进配网会把 STA 配置清空。
// 于是「路由器忙 / DHCP 慢 / 冷启动首次扫信道慢」这类**临时性**连不上，被当成「没有凭据」，
// 用户被迫重新配网 —— 凭据其实一直好好躺在 NVS 里（所以配网页里 SSID 是自动填着的）。
//
// 现在：单次 20s × 最多 3 次（开机累计 60s）；连不上 → 守候模式（保留凭据、后台重连），
// 只有「NVS 里真的没有凭据」或用户长按 5s 才会进配网。
static bool wifiTryConnect(const ProvCreds &c, uint32_t timeoutMs, wl_status_t *lastStatus) {
  if (c.ssid[0] == 0) return false;
  // 先中止上一次尝试：core 处于 connecting 状态时会拒绝新的 WiFi.begin()
  //（"wifi:sta is connecting, cannot set config"），必须用原生 esp_wifi_disconnect。
  esp_wifi_disconnect();
  delay(50);
  WiFi.mode(WIFI_STA);  // 纯 STA：全过程不碰 AP
  WiFi.setSleep(false);
  WiFi.setAutoReconnect(false);
  WiFi.begin(c.ssid, c.pass);
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < timeoutMs) {
    delay(100);
    wdtFeed();
  }
  wl_status_t st = WiFi.status();
  if (lastStatus) *lastStatus = st;
  return st == WL_CONNECTED;
}

// 连上后必须打开自动重连：0.1.22 从没打开过 setAutoReconnect(true)，
// 路由器一重启 / 信号一断，设备就永久离线，唯一的复活手段是重启 → 又可能撞上超时 → 回到配网页。
static bool wifiConnectOk(const ProvCreds &c) {
  (void)c;
  WiFi.setAutoReconnect(true);
  provSetLastFail("");
  Serial.printf("[wifi] connected ip=%s\n", WiFi.localIP().toString().c_str());
  displayShowStatus("Wi-Fi OK", WiFi.localIP().toString().c_str(), nullptr, nullptr, 200);
  return true;
}

// 失败原因写进 NVS：配网页上能直接看到，不用看串口
static void recordWifiFail(const char *tag) {
  char fail[96];
  snprintf(fail, sizeof(fail), "%s status=%d rssi=%d", tag, (int)WiFi.status(), (int)WiFi.RSSI());
  char old[96];
  provGetLastFail(old, sizeof(old));
  if (strcmp(old, fail) != 0) provSetLastFail(fail);  // 内容没变就不写，避免守候模式反复磨 NVS
  Serial.printf("[wifi] %s\n", fail);
}

// 开机连网：最多 STA_CONNECT_ATTEMPTS 次
static bool connectWithRetries(const ProvCreds &c) {
  char l1[64];
  snprintf(l1, sizeof(l1), "%s", c.ssid);
  Serial.printf("[wifi] cred ssid=\"%s\" passlen=%u host=%s:%u\n", c.ssid, (unsigned)strlen(c.pass), c.host, (unsigned)c.port);
  for (int i = 1; i <= STA_CONNECT_ATTEMPTS; i++) {
    displayShowStatus("Wi-Fi", l1, "connecting...", nullptr, 200);
    wl_status_t st = WL_IDLE_STATUS;
    if (wifiTryConnect(c, STA_CONNECT_TIMEOUT_MS, &st)) return wifiConnectOk(c);
    recordWifiFail("connect failed");
    if (i < STA_CONNECT_ATTEMPTS) delay(1000);
  }
  return false;
}

// 0.1.23 守候模式：有凭据但连不上 → **不进配网**，保留凭据后台重连。
// 长按 5s = 清凭据重新配网（唯一的手动入口）。
static void watchMode(const ProvCreds &c) {
  char l1[64];
  snprintf(l1, sizeof(l1), "%s", c.ssid);
  char l2[48];
  snprintf(l2, sizeof(l2), "retry in %ds", (int)(STA_WATCH_RETRY_MS / 1000));
  displayShowStatus("Wi-Fi FAIL", l1, l2, "hold 5s = setup", 200);
  unsigned long nextTry = millis();
  for (;;) {
    buttonPoll();
    if (buttonHeldAtLeast(BTN_SETUP_HOLD_MS)) {
      Serial.println("[watch] long hold -> clear creds, enter setup");
      provClear();
      enterProvision();  // 不返回
    }
    unsigned long now = millis();
    if ((long)(now - nextTry) >= 0) {
      nextTry = now + STA_WATCH_RETRY_MS;
      wl_status_t st = WL_IDLE_STATUS;
      if (wifiTryConnect(c, STA_CONNECT_TIMEOUT_MS, &st)) {
        wifiConnectOk(c);
        return;  // 连上了 → 回主循环
      }
      recordWifiFail("retry failed");
      displayShowStatus("Wi-Fi FAIL", l1, l2, "hold 5s = setup", 200);
    }
    wdtFeed();
    delay(50);
  }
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

  // ★ 0.1.23 状态机：**只有 NVS 里没有凭据才进配网**。
  //   有凭据 → CONNECTING（20s × 3 次）：连上 → RUNNING；连不上 → 守候模式（保留凭据、后台重连）
  //   没凭据 → PROVISIONING（配网页里长按 5s / 设备上长按 5s 都能进来）
  // 上电后先等 1.5s 让 3.3V 稳住（刚上电 Wi-Fi 发射容易把电压拉下去）。
  delay(1500);
  wdtFeed();

  bool haveCreds = provLoad(&s_creds);
  if (!haveCreds) {
    Serial.println("[boot] no wifi creds in NVS -> provisioning");
    enterProvision();  // 阻塞，不返回
  }
  if (!connectWithRetries(s_creds)) {
    Serial.println("[boot] connect failed -> watch mode (creds kept, no re-provision)");
    watchMode(s_creds);  // 连上了才返回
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
  // 长按 5s = 主动重新配网（清掉 Wi-Fi 凭据后进配网）—— 设备在线时也能用。
  if (buttonHeldAtLeast(BTN_SETUP_HOLD_MS)) {
    Serial.println("[btn] hold 5s -> clear creds, enter setup");
    provClear();
    enterProvision();  // 不返回
  }
  // 0.1.23：Wi-Fi 掉线（路由器重启 / 信号断）后自动重连。
  if (WiFi.status() != WL_CONNECTED) {
    unsigned long now = millis();
    if ((long)(now - s_lastWifiOkMs) > 10000) {
      s_lastWifiOkMs = now;
      wl_status_t st = WL_IDLE_STATUS;
      if (wifiTryConnect(s_creds, 15000, &st)) {
        wifiConnectOk(s_creds);
        netSetup(s_creds.host, s_creds.port);
      }
    }
  } else {
    s_lastWifiOkMs = millis();
  }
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
