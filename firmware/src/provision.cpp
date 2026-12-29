// moss-box 配网模块 —— 0.1.22 重写版
//
// 设计见 /mnt/openclaw/docs/moss-box-固件配网重写-2026-12-30.md
//
// 与旧版（0.1.16~0.1.21）的根本区别：
//   - 旧版：开机先开热点、后台 STA 反复重试、长按 5s 也能进配网、扫描用 Arduino 的 scanNetworks
//           → 两份射频状态互相打架（AP 被 STA 换信道打断 / 扫描打断 AP / HTTP 回调阻塞）
//   - 新版：配网是**独占状态**。进来时 WiFi.disconnect(true) → WiFi.mode(WIFI_AP_STA) → softAP
//           → setAutoReconnect(false)，之后不再动 WiFi.mode()；保存写 NVS 后 ESP.restart()。
//           扫描改用原生 esp_wifi_scan_start + 共存参数（coex_background_scan / home_chan_dwell_time），
//           HTTP 侧仍是「/scan 触发即返回 + /scan/result 轮询」的非阻塞协议。

#include "provision.h"
#include "config.h"
#include "settings.h"
#include "display.h"
#include <Arduino.h>
#include <string.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <Preferences.h>
#include <esp_task_wdt.h>
#include <esp_wifi.h>
#include <esp_event.h>
#include <esp_idf_version.h>

static DNSServer s_dns;
static WebServer s_http(80);
static Preferences s_prefs;
static bool s_routesReady = false;
static char s_apSsid[48];

// ------------------------------------------------------------------ NVS

bool provLoad(ProvCreds *out) {
  memset(out, 0, sizeof(*out));
  s_prefs.begin("mossbox", true);
  String ssid = s_prefs.getString("ssid", "");
  String pass = s_prefs.getString("pass", "");
  String host = s_prefs.getString("host", "");
  uint16_t port = s_prefs.getUShort("port", PROV_DEFAULT_PORT);
  s_prefs.end();
  if (ssid.length() == 0) return false;
  strncpy(out->ssid, ssid.c_str(), sizeof(out->ssid) - 1);
  strncpy(out->pass, pass.c_str(), sizeof(out->pass) - 1);
  strncpy(out->host, host.c_str(), sizeof(out->host) - 1);
  out->port = port ? port : PROV_DEFAULT_PORT;
  return true;
}

void provSave(const char *ssid, const char *pass, const char *host, uint16_t port) {
  s_prefs.begin("mossbox", false);
  s_prefs.putString("ssid", ssid);
  s_prefs.putString("pass", pass);
  s_prefs.putString("host", host);
  s_prefs.putUShort("port", port);
  s_prefs.putString("lastfail", "");
  s_prefs.end();
}

// 0.1.23：清凭据（长按 5s 重新配网时用）。只动 Wi-Fi 凭据，不动显示/灯珠设置。
void provClear() {
  s_prefs.begin("mossbox", false);
  s_prefs.remove("ssid");
  s_prefs.remove("pass");
  s_prefs.remove("host");
  s_prefs.remove("port");
  s_prefs.remove("lastfail");
  s_prefs.end();
}

// 上次联网失败的原因：写进 NVS，配网页直接显示（不用看串口）
void provSetLastFail(const char *msg) {
  s_prefs.begin("mossbox", false);
  s_prefs.putString("lastfail", msg ? msg : "");
  s_prefs.end();
}

void provGetLastFail(char *buf, size_t n) {
  if (!buf || n == 0) return;
  buf[0] = 0;
  s_prefs.begin("mossbox", true);
  String s = s_prefs.getString("lastfail", "");
  s_prefs.end();
  snprintf(buf, n, "%s", s.c_str());
}

void provFormatApSsid(char *buf, size_t n) {
  uint64_t mac = ESP.getEfuseMac();
  snprintf(buf, n, "%s%04X", PROV_AP_PREFIX, (uint16_t)(mac & 0xFFFF));
}

// ------------------------------------------------------------------ 工具

static String jsonEscape(const String &s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    char c = s[i];
    if (c == '"' || c == '\\') { o += '\\'; o += c; }
    else if (c == '\n') o += "\\n";
    else o += c;
  }
  return o;
}

static String attrEscape(const String &s) {
  String o;
  for (size_t i = 0; i < s.length(); i++) {
    char ch = s[i];
    if (ch == '&') o += "&amp;";
    else if (ch == '"') o += "&quot;";
    else if (ch == '<') o += "&lt;";
    else if (ch == '>') o += "&gt;";
    else o += ch;
  }
  return o;
}

// "192.168.1.100:18861" / "ws://192.168.1.100:18861/device" -> host + port
static void parseHostPort(String raw, String &host, uint16_t &port) {
  raw.trim();
  if (raw.startsWith("ws://")) raw = raw.substring(5);
  else if (raw.startsWith("http://")) raw = raw.substring(7);
  int slash = raw.indexOf('/');
  if (slash >= 0) raw = raw.substring(0, slash);
  int colon = raw.indexOf(':');
  port = PROV_DEFAULT_PORT;
  if (colon >= 0) {
    int p = raw.substring(colon + 1).toInt();
    if (p > 0 && p <= 65535) port = (uint16_t)p;
    raw = raw.substring(0, colon);
  }
  host = raw;
}

// ------------------------------------------------------------------ 页面

static const char PAGE_HEAD[] PROGMEM = R"rawliteral(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>moss-box 配网</title>
<style>body{font-family:system-ui,sans-serif;background:#0F1115;color:#E8ECEF;margin:0;padding:20px}
h1{font-size:20px;margin:0 0 6px}.card{background:#181C20;border:1px solid #2A3038;border-radius:10px;padding:16px;max-width:460px;margin:0 auto}
label{display:block;margin-top:12px;font-size:13px;color:#8A94A0}
input,select{width:100%;box-sizing:border-box;margin-top:4px;padding:9px;border-radius:7px;border:1px solid #2A3038;background:#0F1115;color:#E8ECEF;font-size:15px}
button{width:100%;margin-top:16px;padding:11px;border:0;border-radius:8px;background:#6B9E78;color:#0F1115;font-weight:700;font-size:15px}
.ap{display:block;text-align:left;width:100%;margin:4px 0;padding:8px;border-radius:6px;border:1px solid #2A3038;background:#12161a;color:#E8ECEF;font-size:13px}
.tip{font-size:12px;color:#8A94A0;line-height:1.6;margin-top:10px}</style></head><body><div class="card">
<h1>moss-box 配网</h1>
<div class="tip"><b>怎么用：</b><br>1) 手机连上设备热点 <b>moss-box-setup-XXXX</b>（无密码）<br>2) 浏览器打开 <b>http://192.168.4.1</b>（本页；此时手机没有外网是正常的）<br>3) 选一个 2.4G Wi-Fi，填密码；「服务器地址」是运行后台那台电脑的 <b>IP:端口</b><br>4) 点最下面「保存并重启」<br><br>屏幕旋转/反色/色彩序/灯珠色序/亮度 已移到<b>后台「作息与地区」→「显示与灯珠」</b>，改完立即生效，不用在这里改。</div>
<form method="POST" action="/save">
<label>附近的 Wi-Fi <a href="/scan" style="color:#6B9E78;float:right;font-size:12px">重试扫描</a></label>
<div id="aps" class="tip">扫描中…</div>
<label for="ssid">Wi-Fi 名称 (SSID)</label><input id="ssid" name="ssid" required value=")rawliteral";

static const char PAGE_SCRIPT[] PROGMEM = R"rawliteral(<script>
function renderAps(list){
  var box=document.getElementById('aps');
  if(!list.length){box.textContent='未发现 2.4G 热点';return;}
  box.innerHTML='';
  list.forEach(function(ap){var b=document.createElement('button');b.type='button';b.className='ap';
    b.textContent=ap.ssid+'  ('+ap.rssi+' dBm)'+(ap.enc?' 🔒':'');
    b.onclick=function(){document.getElementById('ssid').value=ap.ssid;document.getElementById('pass').focus();};
    box.appendChild(b);});
}
// /scan 只触发扫描并立即返回 {scanning:true}；结果靠轮询 /scan/result 取（不堵配网循环）
function pollScan(n){
  fetch('/scan/result').then(r=>r.json()).then(function(res){
    if(res.scanning){ if(n<40){ setTimeout(function(){pollScan(n+1);},400); } else { document.getElementById('aps').textContent='扫描超时，重试扫描'; } return; }
    if(res.error){ document.getElementById('aps').textContent='扫描失败，重试扫描'; return; }
    renderAps(res.list||[]);
  }).catch(function(){ document.getElementById('aps').textContent='扫描失败'; });
}
function startScan(){
  document.getElementById('aps').textContent='扫描中…';
  fetch('/scan').then(r=>r.json()).then(function(res){
    if(res.scanning){ pollScan(0); } else { renderAps(res.list||[]); }
  }).catch(function(){ document.getElementById('aps').textContent='扫描失败'; });
}
startScan();
</script></div></body></html>)rawliteral";

static void handleRoot() {
  ProvCreds c;
  provLoad(&c);
  String hostv;
  if (c.host[0]) {
    hostv = String(c.host);
    if (c.port && c.port != PROV_DEFAULT_PORT) hostv += ":" + String(c.port);
  } else {
    hostv = String(PROV_DEFAULT_HOST) + ":" + String(PROV_DEFAULT_PORT);
  }
  String html;
  html.reserve(5000);
  html += FPSTR(PAGE_HEAD);
  html += attrEscape(String(c.ssid));
  html += "\"><label for=\"pass\">Wi-Fi 密码（无密码留空）</label><input id=\"pass\" name=\"pass\" type=\"password\" value=\"";
  html += attrEscape(String(c.pass));
  html += "\"><label for=\"host\">服务器地址（IP 或 IP:端口，默认端口 " + String(PROV_DEFAULT_PORT) + "）</label><input id=\"host\" name=\"host\" value=\"";
  html += attrEscape(hostv);
  html += "\">";
  html += "<button type='submit'>保存并重启</button></form>";
  html += "<form method='POST' action='/settings/reset'><button type='submit' style='background:#5A6570'>恢复出厂设置并重启</button></form>";
  // 0.1.23：把「当前存了什么」和「上次为什么没连上」直接写在页面上（不用看串口）。
  {
    char lastFail[96];
    provGetLastFail(lastFail, sizeof(lastFail));
    html += "<div class='tip' style='margin-top:16px'><b>设备当前状态</b><br>";
    html += String("已保存 Wi-Fi：") + (c.ssid[0] ? String(c.ssid) : String("（无）")) + "<br>";
    html += String("密码：") + (c.pass[0] ? String("已保存") : String("空"));
    if (c.ssid[0] && !c.pass[0]) html += String("（若这个 Wi-Fi 加密，请重新填密码；空密码一定连不上）");
    html += String("<br>服务器：") + hostv;
    if (lastFail[0]) html += String("<br>上次联网失败：") + String(lastFail);
    html += "</div>";
  }
  // 搜不到热点时的手动添加办法（列表里搜不到 ≠ 热点没广播，两种情况都能用）
  html += "<div class='tip' style='margin-top:12px'><b>手机列表里搜不到这个热点？</b><br>"
          "在手机 WLAN 设置里选「添加网络」/「手动添加」，SSID 手填 <b>" + String(s_apSsid) +
          "</b>，安全性选「开放 / 无密码」，连上后浏览器打开 <b>http://192.168.4.1</b><br>"
          "（本热点信道：" + String((int)WiFi.channel()) + "）</div>";
  html += FPSTR(PAGE_SCRIPT);
  s_http.send(200, "text/html", html);
}

// ------------------------------------------------------------------ 扫描（原生 API + 共存参数）
//
// 为什么不用 Arduino 的 WiFi.scanNetworks()：它的 wifi_scan_config_t 不带
// coex_background_scan，AP+STA 共存时扫描会长时间离开 home channel，热点的信标被打断。
// 这里直接调 esp_wifi_scan_start 带共存参数；HTTP 侧仍是「触发即返回 + 轮询取结果」。

static bool s_scanRunning = false;
static bool s_scanErr = false;
static unsigned long s_scanStart = 0;
static String s_scanJson;
static esp_event_handler_instance_t s_scanEvInst = nullptr;
static volatile bool s_scanDone = false;

// WIFI_EVENT_SCAN_DONE → 置位。不用时间猜扫描有没有结束。
static void onWifiEvent(void *arg, esp_event_base_t base, int32_t id, void *data) {
  (void)arg; (void)data;
  if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) s_scanDone = true;
}

static void scanBegin() {
  if (!s_scanEvInst) {
    esp_event_handler_instance_register(WIFI_EVENT, WIFI_EVENT_SCAN_DONE, &onWifiEvent, nullptr, &s_scanEvInst);
  }
  s_scanDone = false;
  s_scanRunning = true;
  s_scanErr = false;
  s_scanJson = "";
  s_scanStart = millis();
  wifi_scan_config_t cfg;
  memset(&cfg, 0, sizeof(cfg));
  cfg.ssid = nullptr;
  cfg.bssid = nullptr;
  cfg.channel = 0;                 // 扫全部信道
  cfg.show_hidden = false;
  cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
  cfg.scan_time.active.min = 100;
  cfg.scan_time.active.max = 120;
  cfg.home_chan_dwell_time = 30;   // 两次信道扫描之间回到 home channel 停留的时间(ms)：给 AP 发信标
  cfg.coex_background_scan = true; // 共存后台扫描：扫的同时不忘回 home channel 服务 AP 客户端
  esp_err_t err = esp_wifi_scan_start(&cfg, false);  // false = 异步，立刻返回
  if (err != ESP_OK) {
    Serial.printf("[prov] esp_wifi_scan_start err=%d\n", (int)err);
    s_scanRunning = false;
    s_scanErr = true;
  }
}

// 在 provRun() 的循环里每圈调用一次（非阻塞）
static void scanPoll() {
  if (!s_scanRunning) return;
  if (!s_scanDone) {
    if (millis() - s_scanStart > 10000) {  // 兜底超时，不让状态卡死
      s_scanRunning = false;
      s_scanErr = true;
    }
    return;
  }
  uint16_t n = 0;
  if (esp_wifi_scan_get_ap_num(&n) != ESP_OK) {
    s_scanRunning = false;
    s_scanErr = true;
    return;
  }
  if (n > 32) n = 32;  // 最多列 32 个，够配网用
  wifi_ap_record_t *recs = (wifi_ap_record_t *)calloc(n, sizeof(wifi_ap_record_t));
  if (!recs) { s_scanRunning = false; s_scanErr = true; return; }
  uint16_t got = n;
  if (esp_wifi_scan_get_ap_records(&got, recs) != ESP_OK) {
    free(recs);
    s_scanRunning = false;
    s_scanErr = true;
    return;
  }
  String json = "[";
  bool first = true;
  for (uint16_t i = 0; i < got; i++) {
    String s((const char *)recs[i].ssid);
    if (s.length() == 0) continue;
    if (!first) json += ",";
    first = false;
    json += "{\"ssid\":\"" + jsonEscape(s) + "\",\"rssi\":" + String((int)recs[i].rssi) +
            ",\"enc\":" + String(recs[i].authmode != WIFI_AUTH_OPEN ? "true" : "false") + "}";
  }
  json += "]";
  free(recs);
  s_scanJson = json;
  s_scanDone = false;
  s_scanRunning = false;
}

static void handleScan() {
  if (!s_scanRunning) scanBegin();
  s_http.send(200, "application/json", s_scanRunning ? "{\"scanning\":true}" : "{\"scanning\":false,\"error\":true,\"list\":[]}");
}

static void handleScanResult() {
  if (s_scanRunning) {
    s_http.send(200, "application/json", "{\"scanning\":true}");
    return;
  }
  if (s_scanErr) {
    s_scanErr = false;
    s_http.send(200, "application/json", "{\"scanning\":false,\"error\":true,\"list\":[]}");
    return;
  }
  s_http.send(200, "application/json", "{\"scanning\":false,\"list\":" + (s_scanJson.length() ? s_scanJson : String("[]")) + "}");
}

// ------------------------------------------------------------------ 保存 / 重置

static void handleSave() {
  Serial.printf("[prov] %s called\n", __func__);
  String ssid = s_http.arg("ssid");
  String pass = s_http.arg("pass");
  String hostRaw = s_http.arg("host");
  String host;
  uint16_t port;
  parseHostPort(hostRaw, host, port);
  if (ssid.length() == 0 || host.length() == 0) {
    s_http.send(400, "text/plain", "ssid/host required");
    return;
  }
  provSave(ssid.c_str(), pass.c_str(), host.c_str(), port);
  // 0.1.23：写完立刻回读校验 —— 校验不过就当没保存成功，不能让用户以为存上了。
  {
    ProvCreds ck;
    bool ok = provLoad(&ck);
    if (!ok || strcmp(ck.ssid, ssid.c_str()) != 0 || strcmp(ck.pass, pass.c_str()) != 0) {
      Serial.printf("[prov] save verify FAILED ssid=\"%s\"\n", ssid.c_str());
      s_http.send(500, "text/html",
                  "<meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
                  "<body style='background:#0F1115;color:#E8ECEF;font-family:sans-serif;padding:24px'>"
                  "<h3>保存失败（凭据写入校验不通过），请再点一次保存</h3></body>");
      return;
    }
    Serial.printf("[prov] save verified ssid=\"%s\" passlen=%u\n", ck.ssid, (unsigned)strlen(ck.pass));
  }
  char l1[64];
  snprintf(l1, sizeof(l1), "%s", ssid.c_str());
  displayShowStatus("SAVED", l1, hostRaw.c_str(), "rebooting...", 255);
  s_http.send(200, "text/html",
              "<meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>"
              "<body style='background:#0F1115;color:#E8ECEF;font-family:sans-serif;padding:24px'>"
              "<h3>已保存，设备正在重启连接…</h3></body>");
  delay(800);
  ESP.restart();
}

static String okPage(const char *msg) {
  String h = "<!doctype html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>";
  h += "<body style='background:#0F1115;color:#E8ECEF;font-family:system-ui,sans-serif;padding:24px'><h3>";
  h += msg;
  h += "</h3></body></html>";
  return h;
}

static void handleSettingsReset() {
  Serial.printf("[prov] %s called\n", __func__);
  DevSettings s;
  settingsResetToDefaults(&s);
  s_http.send(200, "text/html", okPage("已恢复出厂设置，设备正在重启…"));
  delay(800);
  ESP.restart();
}

static void setupRoutes() {
  if (s_routesReady) return;
  s_routesReady = true;
  s_http.on("/", HTTP_GET, handleRoot);
  s_http.on("/scan", HTTP_GET, handleScan);
  s_http.on("/scan/result", HTTP_GET, handleScanResult);
  s_http.on("/save", HTTP_POST, handleSave);
  s_http.on("/settings", HTTP_GET, []() {
    s_http.sendHeader("Location", "/", true);
    s_http.send(302, "text/plain", "");
  });
  s_http.on("/settings/reset", HTTP_POST, handleSettingsReset);
  s_http.onNotFound([]() {
    s_http.sendHeader("Location", "http://192.168.4.1/", true);
    s_http.send(302, "text/plain", "");
  });
}

// ------------------------------------------------------------------ 配网主循环

void provRun(const char *apSsid) {
  Serial.println("[prov] enter setup mode");
  snprintf(s_apSsid, sizeof(s_apSsid), "%s", apSsid);
  Serial.printf("[prov] AP=%s\n", s_apSsid);

  // 独占、干净的射频状态（顺序不能反）：
  //   esp_wifi_disconnect() 清掉 STA 连接；清空 STA 配置；关掉 Arduino 层与 IDF 层的
  //   自动连接/自动重连；mode(AP_STA) 起 AP 接口；softAP 起热点。
  // 之后整个配网期间不再动 WiFi.mode()（动了会把热点关掉）。
  //
  // ★ 0.1.24：这段**回到 0.1.21 的已验证写法**。0.1.22 改了三处后，配网热点在手机上
  //   完全搜不到（固件打印 softAP ok=1、AP 也在发心跳，但空中没有信标）：
  //     ① esp_wifi_disconnect() 被换成了 WiFi.disconnect(true)
  //        （Arduino 的 disconnect 第一个参数是 wifioff —— 语义完全不同）
  //     ② esp_wifi_set_auto_connect(false)（IDF 层）**被删了**
  //        → STA 配置被清成全 0 后驱动仍在自动连接/扫信道，单射频被拖离 home channel，
  //          AP 信标发不出去 —— 手机搜不到热点
  //     ③ setAutoReconnect(false) 从 mode() 之前挪到了之后
  esp_wifi_disconnect();
  {
    wifi_config_t empty;
    memset(&empty, 0, sizeof(empty));
    esp_wifi_set_config(WIFI_IF_STA, &empty);
  }
  WiFi.setAutoReconnect(false);
#if ESP_IDF_VERSION < ESP_IDF_VERSION_VAL(5, 0, 0)
  esp_wifi_set_auto_connect(false);  // ★ 0.1.24 补回：IDF 层也必须关掉自动连接
#endif
  WiFi.mode(WIFI_AP_STA);
  delay(100);

  bool ok = false;
  for (int i = 0; i < 3 && !ok; i++) {
    // 开放网络（无密码）、信道 1、不隐藏、最多 6 个客户端
    ok = WiFi.softAP(apSsid, "", 1, 0, 6);
    if (!ok) {
      Serial.printf("[prov] softAP 第 %d 次失败，重试\n", i + 1);
      delay(300);
    }
  }
  Serial.printf("[prov] softAP ok=%d ssid=%s ip=%s ch=%d hidden=0 mac=%s\n",
                ok ? 1 : 0, apSsid,
                WiFi.softAPIP().toString().c_str(),
                (int)WiFi.channel(),
                WiFi.softAPmacAddress().c_str());

  s_dns.start(53, "*", WiFi.softAPIP());
  setupRoutes();
  s_http.begin();

  displayShowProvision(apSsid, (int)WiFi.softAPgetStationNum());
  Serial.println("[prov] screen ok");

  uint32_t lastReport = 0;
  int lastClients = -1;
  for (;;) {
    s_dns.processNextRequest();
    s_http.handleClient();
    scanPoll();             // 非阻塞推进扫描
    esp_task_wdt_reset();
    if (millis() - lastReport > 5000) {
      lastReport = millis();
      int st = (int)WiFi.softAPgetStationNum();
      Serial.printf("[prov] AP alive stations=%d\n", st);
      if (st != lastClients) {
        lastClients = st;
        displayShowProvision(s_apSsid, st);
      }
    }
    delay(2);
  }
}
