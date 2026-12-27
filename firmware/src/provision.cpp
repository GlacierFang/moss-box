#include "provision.h"
#include "config.h"
#include "button.h"
#include "settings.h"
#include <Arduino.h>
#include <string.h>
#include <esp_task_wdt.h>
#include <WiFi.h>
#include <DNSServer.h>
#include <WebServer.h>
#include <Preferences.h>
#include <ESPmDNS.h>

static DNSServer s_dns;
static WebServer s_http(80);
static Preferences s_prefs;
static volatile bool s_exitReq = false;
static bool s_routesReady = false;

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
  s_prefs.end();
}

void provFormatApSsid(char *buf, size_t n) {
  uint64_t mac = ESP.getEfuseMac();
  snprintf(buf, n, "%s%04X", PROV_AP_PREFIX, (uint16_t)(mac & 0xFFFF));
}

void provisionRequestExit() { s_exitReq = true; }
bool provisionExitRequested() { return s_exitReq; }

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

static const char PAGE_HEAD[] PROGMEM = R"rawliteral(<!doctype html><html><head><meta charset="utf-8">
<meta name="viewport" content="width=device-width,initial-scale=1"><title>moss-box 配网</title>
<style>body{font-family:system-ui,sans-serif;background:#0F1115;color:#E8ECEF;margin:0;padding:20px}
h1{font-size:20px;margin:0 0 6px}.card{background:#181C20;border:1px solid #2A3038;border-radius:10px;padding:16px;max-width:460px;margin:0 auto}
label{display:block;margin-top:12px;font-size:13px;color:#8A94A0}
input{width:100%;box-sizing:border-box;margin-top:4px;padding:9px;border-radius:7px;border:1px solid #2A3038;background:#0F1115;color:#E8ECEF;font-size:15px}
button{width:100%;margin-top:16px;padding:11px;border:0;border-radius:8px;background:#6B9E78;color:#0F1115;font-weight:700;font-size:15px}
.ap{display:block;text-align:left;width:100%;margin:4px 0;padding:8px;border-radius:6px;border:1px solid #2A3038;background:#12161a;color:#E8ECEF;font-size:13px}
.tip{font-size:12px;color:#8A94A0;line-height:1.6;margin-top:10px}</style></head><body><div class="card">
<h1>moss-box 配网</h1>
<div class="tip"><b>首次开机：</b><br>1) 手机连上设备热点 <b>moss-box-setup-XXXX</b>（无密码；若要求输入则填 mossbox）<br>2) 浏览器打开 <b>http://192.168.4.1</b>（本页；此时手机没有外网是正常的）<br>3) 选一个 2.4G Wi-Fi，填密码<br>4) 「服务器地址」填运行后台那台电脑的 <b>IP:端口</b>（默认已预填，不要改端口）<br>5) 点「保存并重启」→ 设备重启并自动连上后台<br><br><b>退出设置：</b>断开手机热点，或在设备上短按一下按键。<br>要改屏幕方向 / 灯珠色序 / 亮度，点下方「显示与灯珠设置」。</div>
<form method="POST" action="/save">
<label>附近的 Wi-Fi <a href="/scan" style="color:#6B9E78;float:right;font-size:12px">重试扫描</a></label>
<div id="aps" class="tip">扫描中…</div>
<label for="ssid">Wi-Fi 名称 (SSID)</label><input id="ssid" name="ssid" required>
<label for="pass">Wi-Fi 密码（无密码留空）</label><input id="pass" name="pass" type="password">
<label for="host">服务器地址（IP 或 IP:端口，默认端口 )rawliteral";
static const char PAGE_TAIL[] PROGMEM = R"rawliteral(）</label>
<input id="host" name="host" value=")rawliteral";
static const char PAGE_TAIL2[] PROGMEM = R"rawliteral(" required>
<button type="submit">保存并重启</button>
<a href="/settings" style="display:block;margin-top:14px;color:#6B9E78;font-size:14px;text-align:center">显示与灯珠设置 →</a></form>
<script>
fetch('/scan').then(r=>r.json()).then(list=>{
  var box=document.getElementById('aps');
  if(!list.length){box.textContent='未发现 2.4G 热点';return;}
  box.innerHTML='';
  list.forEach(function(ap){var b=document.createElement('button');b.type='button';b.className='ap';
    b.textContent=ap.ssid+'  ('+ap.rssi+' dBm)'+(ap.enc?' 🔒':'');
    b.onclick=function(){document.getElementById('ssid').value=ap.ssid;document.getElementById('pass').focus();};
    box.appendChild(b);});
}).catch(function(){document.getElementById('aps').textContent='扫描失败';});
</script></div></body></html>)rawliteral";

static void handleRoot() {
  String html;
  html.reserve(3000);
  html += FPSTR(PAGE_HEAD);
  html += String(PROV_DEFAULT_PORT);
  html += FPSTR(PAGE_TAIL);
  html += String(PROV_DEFAULT_HOST) + ":" + String(PROV_DEFAULT_PORT);
  html += FPSTR(PAGE_TAIL2);
  s_http.send(200, "text/html", html);
}

static void handleScan() {
  // 异步扫描：同步 scanNetworks 会阻塞好几秒 → 超看门狗直接重启（配网时手机连上就崩）
  int n = WiFi.scanNetworks(true, false);
  uint32_t t0 = millis();
  while (n == WIFI_SCAN_RUNNING && millis() - t0 < 8000) {
    esp_task_wdt_reset();
    delay(30);
    n = WiFi.scanComplete();
  }
  if (n < 0) n = 0;
  String json = "[";
  bool first = true;
  for (int i = 0; i < n; i++) {
    String s = WiFi.SSID(i);
    if (s.length() == 0) continue;
    if (!first) json += ",";
    first = false;
    json += "{\"ssid\":\"" + jsonEscape(s) + "\",\"rssi\":" + String(WiFi.RSSI(i)) +
            ",\"enc\":" + String(WiFi.encryptionType(i) != WIFI_AUTH_OPEN ? "true" : "false") + "}";
  }
  json += "]";
  WiFi.scanDelete();
  s_http.send(200, "application/json", json);
}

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

static String settingsPage(const DevSettings &s) {
  String h;
  h.reserve(4200);
  h += "<!doctype html><html><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'>";
  h += "<title>moss-box 显示与灯珠</title><style>body{font-family:system-ui,sans-serif;background:#0F1115;color:#E8ECEF;margin:0;padding:20px}";
  h += ".card{background:#181C20;border:1px solid #2A3038;border-radius:10px;padding:16px;max-width:460px;margin:0 auto}";
  h += ".sec{margin-top:14px;color:#E8ECEF;font-size:15px;font-weight:600}";
  h += "select,input[type=range]{width:100%;box-sizing:border-box;margin-top:4px;padding:9px;border-radius:7px;border:1px solid #2A3038;background:#0F1115;color:#E8ECEF}";
  h += "button{width:100%;margin-top:18px;padding:11px;border:0;border-radius:8px;background:#6B9E78;color:#0F1115;font-weight:700}";
  h += "p{font-size:12px;color:#8A94A0;line-height:1.6}</style></head><body><div class='card'><h1>显示与灯珠设置</h1>";
  h += "<form method='POST' action='/settings/save'>";
  h += "<div class='sec'>屏幕旋转</div><select name='rot'>";
  for (int i = 0; i < 4; i++) {
    h += "<option value='" + String(i) + "'" + (s.rot == i ? " selected" : "") + ">" + String(i * 90) + " 度</option>";
  }
  h += "</select>";
  h += "<div class='sec'>屏幕反色</div><select name='inv'>";
  h += "<option value='0'" + String(s.invert ? "" : " selected") + ">正常</option>";
  h += "<option value='1'" + String(s.invert ? " selected" : "") + ">反色</option></select>";
  h += "<div class='sec'>屏幕色彩序</div><select name='rgb'>";
  h += "<option value='0'" + String(s.rgbOrder ? "" : " selected") + ">RGB（正常）</option>";
  h += "<option value='1'" + String(s.rgbOrder ? " selected" : "") + ">BGR（红蓝互换）</option></select>";
  h += "<div class='sec'>灯珠色序</div><select name='ledord'>";
  h += "<option value='1'" + String(s.ledGrb ? " selected" : "") + ">GRB（WS2812B 常见）</option>";
  h += "<option value='0'" + String(s.ledGrb ? "" : " selected") + ">RGB</option></select>";
  h += "<div class='sec'>灯珠亮度 " + String(s.ledBrightness) + "</div>";
  h += "<input type='range' name='ledbrt' min='1' max='255' value='" + String(s.ledBrightness) + "'>";
  h += "<button type='submit'>保存并重启</button></form>";
  h += "<form method='POST' action='/settings/reset'><button type='submit' style='background:#5A6570'>恢复出厂设置并重启</button></form>";
  h += "<p>设置保存在设备内部，不用重新烧固件；保存后设备自动重启生效。<br>如果画面方向/颜色不对，改这里最快。</p>";
  h += "</div></body></html>";
  return h;
}

static void handleSettings() {
  DevSettings s;
  settingsLoad(&s);
  s_http.send(200, "text/html", settingsPage(s));
}

static void handleSettingsSave() {
  Serial.printf("[prov] %s called\n", __func__);
  DevSettings s;
  settingsLoad(&s);
  s.rot = (uint8_t)constrain(s_http.arg("rot").toInt(), 0, 3);
  s.invert = (s_http.arg("inv") == "1") ? 1 : 0;
  s.rgbOrder = (s_http.arg("rgb") == "1") ? 1 : 0;
  s.ledGrb = (s_http.arg("ledord") == "0") ? 0 : 1;
  int brt = s_http.arg("ledbrt").toInt();
  s.ledBrightness = (uint8_t)constrain(brt > 0 ? brt : LED_BRIGHTNESS, 1, 255);
  settingsSave(&s);
  s_http.send(200, "text/html", okPage("已保存，设备正在重启…"));
  delay(800);
  ESP.restart();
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
  s_http.on("/save", HTTP_POST, handleSave);
  s_http.on("/settings", HTTP_GET, handleSettings);
  s_http.on("/settings/save", HTTP_POST, handleSettingsSave);
  s_http.on("/settings/reset", HTTP_POST, handleSettingsReset);
  s_http.onNotFound([]() {
    s_http.sendHeader("Location", "http://192.168.4.1/", true);
    s_http.send(302, "text/plain", "");
  });
}

bool provStart(const char *apSsid) {
  s_exitReq = false;
  WiFi.disconnect(true);
  delay(120);
  WiFi.mode(WIFI_AP_STA);
  // ESP32-C3 的 SoftAP 只支持信道 1 —— 显式写死，别让默认值碰上别的信道
  bool ok = false;
  for (int i = 0; i < 3 && !ok; i++) {
    // 开放网络（无密码）、最多 6 个客户端、信道 1
    // 签名是 (ssid, passphrase, channel, ssid_hidden, max_connection)
    // ★ 第 3 个是信道、第 4 个是隐藏 SSID —— 别再写反成 (…, 6, 1) 把热点藏了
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
  return ok;
}

void provLoop() {
  uint32_t lastReport = 0;
  while (!s_exitReq) {
    s_dns.processNextRequest();
    s_http.handleClient();
    buttonPoll();
    esp_task_wdt_reset();
    // 每 5 秒报一次：热点是否还活着、有没有设备连上
    if (millis() - lastReport > 5000) {
      lastReport = millis();
      Serial.printf("[prov] AP alive stations=%d\n", (int)WiFi.softAPgetStationNum());
    }
    delay(2);
  }
  s_http.stop();
  s_dns.stop();
  WiFi.softAPdisconnect(true);
}

void provRun(const char *apSsid) {
  provStart(apSsid);
  provLoop();
}
