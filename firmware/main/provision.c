/*
 * moss-box 配网模块 —— 纯 ESP-IDF
 *
 * 结构与 ai-agent-pet/firmware/main/provision.c 同源（那边已实机验证），
 * 本文件按 moss-box 的需求改了三处：
 *   1) 凭据 NVS：namespace "mossbox"，key 与旧 Arduino 版一致（换固件不丢设置）；
 *   2) 热点：WPA2 加密，密码由 MAC 派生并显示在设备屏幕上（手机才搜得到）；
 *   3) captive portal + 迷你 DNS：手机连上热点自动弹配网页。
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "esp_system.h"
#include "esp_http_server.h"
#include "nvs.h"

#include "provision.h"
#include "config.h"

/* 拷贝字符串：总是留结尾 0，超长截断。比 strncpy 干净（-Werror=stringop-truncation）。 */
static void copy_str(char *dst, size_t cap, const char *src)
{
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = 0; return; }
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = 0;
}

static const char *TAG = "prov";

#define NVS_NS          "mossbox"
#define NVS_KEY_SSID    "ssid"
#define NVS_KEY_PASS    "pass"
#define NVS_KEY_HOST    "host"
#define NVS_KEY_PORT    "port"

#define AP_SSID_PREFIX  PROV_AP_PREFIX
#define AP_IP           "192.168.4.1"
#define AP_MAX_CONN     4

/* 连不上时重试多少次才回落配网 AP。凭据不会因为这个被清掉。 */
#define STA_MAX_RETRY   30
#define STA_RETRY_DELAY_US (2 * 1000 * 1000)
#define STA_CONNECT_TIMEOUT_US (30 * 1000 * 1000)

static prov_state_cb_t s_cb;
static prov_state_t    s_state = PROV_ST_IDLE;
static int             s_fail_count;
static bool            s_has_creds;
static bool            s_ap_started;
static bool            s_wifi_started;
static char            s_ip[16];
static httpd_handle_t  s_http;

static SemaphoreHandle_t s_ip_sem;
static esp_timer_handle_t s_retry_timer;
static esp_timer_handle_t s_ap_timer;
static esp_timer_handle_t s_connect_timer;

static bool            s_provisioning;
static SemaphoreHandle_t s_scan_sem;
static prov_ap_t       s_scan_aps[PROV_AP_MAX];
static int             s_scan_count;
static char            s_scan_error[48];
static char            s_last_error[32];


/* ---------------- NVS ---------------- */

static esp_err_t nvs_read_str(const char *key, char *buf, size_t len)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) return err;
    size_t out = len;
    err = nvs_get_str(h, key, buf, &out);
    nvs_close(h);
    if (err != ESP_OK) {
        buf[0] = 0;
        return err;
    }
    buf[len - 1] = 0;
    return ESP_OK;
}

static esp_err_t nvs_read_u16(const char *key, uint16_t *out)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READONLY, &h);
    if (err != ESP_OK) return err;
    err = nvs_get_u16(h, key, out);
    nvs_close(h);
    return err;
}

/* 把 "host:port" 拆成 host 和 port。没写端口时 port=0（= 用默认端口）。 */
static void split_addr(const char *in, char *host_only, size_t host_len, uint16_t *port)
{
    host_only[0] = 0;
    if (port) *port = 0;
    if (!in) return;
    while (*in == ' ') in++;
    const char *colon = strrchr(in, ':');
    if (colon) {
        long p = strtol(colon + 1, NULL, 10);
        size_t n = (size_t)(colon - in);
        if (n >= host_len) n = host_len - 1;
        memcpy(host_only, in, n);
        host_only[n] = 0;
        if (port && p > 0 && p < 65536) *port = (uint16_t)p;
    } else {
        size_t n = strlen(in);
        if (n >= host_len) n = host_len - 1;
        memcpy(host_only, in, n);
        host_only[n] = 0;
    }
}

esp_err_t provision_load_credentials(prov_creds_t *out, bool *found)
{
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));
    if (found) *found = false;

    char buf[PROV_HOST_MAX] = {0};
    if (nvs_read_str(NVS_KEY_SSID, out->ssid, sizeof(out->ssid)) != ESP_OK) {
        return ESP_ERR_NOT_FOUND;
    }
    if (out->ssid[0] == 0) return ESP_ERR_NOT_FOUND;

    nvs_read_str(NVS_KEY_PASS, out->pass, sizeof(out->pass));
    /* host 可能不存在（旧 NVS 里只有 SSID/密码）—— 读失败就保持空，别用栈上垃圾。 */
    if (nvs_read_str(NVS_KEY_HOST, buf, sizeof(buf)) == ESP_OK) {
        copy_str(out->host, sizeof(out->host), buf);
    }
    uint16_t stored_port = 0;
    if (nvs_read_u16(NVS_KEY_PORT, &stored_port) == ESP_OK) {
        out->port = stored_port;
    }
    if (out->port == 0 && out->host[0]) {
        char host_only[PROV_HOST_MAX] = {0};
        uint16_t p = 0;
        split_addr(out->host, host_only, sizeof(host_only), &p);
        if (p) {
            copy_str(out->host, sizeof(out->host), host_only);
            out->port = p;
        }
    }

    if (found) *found = true;
    s_has_creds = true;
    return ESP_OK;
}

esp_err_t provision_save_credentials(const char *ssid, const char *pass, const char *host)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;

    char host_only[PROV_HOST_MAX] = {0};
    uint16_t port = 0;
    split_addr(host, host_only, sizeof(host_only), &port);

    err = nvs_set_str(h, NVS_KEY_SSID, ssid ? ssid : "");
    if (err == ESP_OK) err = nvs_set_str(h, NVS_KEY_PASS, pass ? pass : "");
    if (err == ESP_OK) err = nvs_set_str(h, NVS_KEY_HOST, host_only);
    if (err == ESP_OK) err = nvs_set_u16(h, NVS_KEY_PORT, port);
    if (err == ESP_OK) err = nvs_commit(h);
    nvs_close(h);

    if (err == ESP_OK) {
        s_has_creds = true;
        ESP_LOGI(TAG, "credentials saved (host=%s port=%u)", host_only, port);
    }
    return err;
}

esp_err_t provision_clear_credentials(void)
{
    nvs_handle_t h;
    esp_err_t err = nvs_open(NVS_NS, NVS_READWRITE, &h);
    if (err != ESP_OK) return err;
    nvs_erase_key(h, NVS_KEY_SSID);
    nvs_erase_key(h, NVS_KEY_PASS);
    nvs_erase_key(h, NVS_KEY_HOST);
    nvs_erase_key(h, NVS_KEY_PORT);
    err = nvs_commit(h);
    nvs_close(h);
    s_has_creds = false;
    return err;
}


/* ---------------- 热点名与密码 ---------------- */

void provision_get_ap_ssid(char *buf, size_t len)
{
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    snprintf(buf, len, "%s%02X%02X%02X%02X",
             AP_SSID_PREFIX, mac[2], mac[3], mac[4], mac[5]);
}

void provision_get_ap_pass(char *buf, size_t len)
{
    uint8_t mac[6] = {0};
    esp_read_mac(mac, ESP_MAC_WIFI_STA);
    /* ⚠️ 只能 8 个字符：IDF 的 wifi_ap_config_t.password 是 9 字节（含结尾 0），
       WPA2-PSK 的 PSK 也就是 8 字节（SSID + 密码算出来的 32 字节 PMK）。
       ai-agent-pet 那里用了 13 位，strncpy 会截断成 8 位，屏幕上显示的和实际生效的对不上。 */
    snprintf(buf, len, "%02X%02X%02X%02X",
             mac[2], mac[3], mac[4], mac[5]);
}

void provision_get_ip(char *buf, size_t len)
{
    if (!buf || len == 0) return;
    copy_str(buf, len, s_ip);
    buf[len - 1] = 0;
}

int  provision_fail_count(void) { return s_fail_count; }
bool provision_has_credentials(void) { return s_has_creds; }
const char *provision_last_error(void) { return s_last_error; }

static void set_state(prov_state_t st, const char *msg)
{
    s_state = st;
    if (s_cb) s_cb(st, msg);
}

static const char *state_name(prov_state_t st)
{
    switch (st) {
    case PROV_ST_AP:         return "ap";
    case PROV_ST_CONNECTING: return "connecting";
    case PROV_ST_CONNECTED:  return "connected";
    case PROV_ST_FAILED:     return "failed";
    default:                 return "waiting";
    }
}

const char *provision_state_name(void) { return state_name(s_state); }


/* ---------------- 扫描 ---------------- */

static const char *disconnect_reason_text(uint8_t reason)
{
    switch (reason) {
    case WIFI_REASON_NO_AP_FOUND:
    case WIFI_REASON_NO_AP_FOUND_IN_AUTHMODE_THRESHOLD:
    case WIFI_REASON_NO_AP_FOUND_IN_RSSI_THRESHOLD:
        return "not found";
    case WIFI_REASON_AUTH_FAIL:
    case WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT:
    case WIFI_REASON_HANDSHAKE_TIMEOUT:
        return "bad password";
    case WIFI_REASON_ASSOC_FAIL:
    case WIFI_REASON_CONNECTION_FAIL:
        return "connection failed";
    default:
        return "disconnected";
    }
}

static int collect_aps(const wifi_ap_record_t *recs, int count, prov_ap_t *out, int max)
{
    int n = 0;
    for (int i = 0; i < count && n < max; i++) {
        char ssid[PROV_SSID_MAX];
        copy_str(ssid, sizeof(ssid), (const char *)recs[i].ssid);
        ssid[sizeof(ssid) - 1] = 0;
        if (ssid[0] == 0) continue;

        bool dup = false;
        for (int j = 0; j < n; j++) {
            if (strcmp(out[j].ssid, ssid) == 0) { dup = true; break; }
        }
        if (dup) continue;

        copy_str(out[n].ssid, sizeof(out[n].ssid), ssid);
        out[n].ssid[sizeof(out[n].ssid) - 1] = 0;
        out[n].rssi = recs[i].rssi;
        out[n].secured = (recs[i].authmode != WIFI_AUTH_OPEN);
        n++;
    }
    return n;
}

const char *provision_scan_error(void) { return s_scan_error; }

int provision_scan_wifi(prov_ap_t *out, int max)
{
    if (!out || max <= 0) return -1;

    if (s_scan_sem) {
        while (xSemaphoreTake(s_scan_sem, 0) == pdTRUE) { }
    }
    s_scan_count = 0;
    s_scan_error[0] = 0;

    wifi_scan_config_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.show_hidden = false;
    cfg.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    cfg.scan_time.active.min = 100;
    cfg.scan_time.active.max = 120;
    cfg.scan_time.passive = 360;
    cfg.home_chan_dwell_time = 30;
    cfg.coex_background_scan = true;

    esp_err_t err = esp_wifi_scan_start(&cfg, false);
    if (err != ESP_OK) {
        snprintf(s_scan_error, sizeof(s_scan_error), "%s", esp_err_to_name(err));
        ESP_LOGW(TAG, "scan start failed: %s", s_scan_error);
        return -1;
    }

    if (!s_scan_sem || xSemaphoreTake(s_scan_sem, pdMS_TO_TICKS(10000)) != pdTRUE) {
        snprintf(s_scan_error, sizeof(s_scan_error), "timeout");
        ESP_LOGW(TAG, "scan timeout");
        return -1;
    }

    if (s_scan_count <= 0) {
        ESP_LOGI(TAG, "scan done: 0 aps");
        return 0;
    }

    int n = s_scan_count < max ? s_scan_count : max;
    memcpy(out, s_scan_aps, (size_t)n * sizeof(prov_ap_t));
    ESP_LOGI(TAG, "scan done: %d aps", n);
    return n;
}

/* ---------------- HTTP 配网页 ---------------- */

static const char SETUP_HTML[] =
    "<!DOCTYPE html><html lang=\"zh-CN\"><head>"
    "<meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>moss-box 配网</title>"
    "<style>"
    "body{font-family:-apple-system,system-ui,sans-serif;margin:0;padding:20px;"
    "background:#0F1115;color:#E8ECEF}"
    "h1{font-size:22px;margin:0 0 6px}"
    ".sub{color:#8A94A0;font-size:14px;margin-bottom:20px;line-height:1.6}"
    "label{display:block;font-size:13px;font-weight:600;color:#8A94A0;margin:16px 0 6px}"
    "input{width:100%;box-sizing:border-box;padding:12px;font-size:16px;"
    "border:1px solid #2A3038;border-radius:10px;background:#12161a;color:#E8ECEF;outline:none}"
    "input:focus{border-color:#6B9E78}"
    "button.submit-btn{width:100%;margin-top:24px;padding:14px;font-size:17px;font-weight:700;"
    "border:0;border-radius:10px;background:#6B9E78;color:#0F1115;cursor:pointer}"
    ".tip{background:#181C20;border:1px solid #2A3038;border-radius:12px;padding:14px 16px;font-size:14px;"
    "line-height:1.7;margin-bottom:18px}"
    ".hint{font-size:12px;color:#8A94A0;margin-top:4px;line-height:1.4}"
    ".apbtn{display:block;width:100%;margin:5px 0;padding:10px 12px;font-size:15px;"
    "border:1px solid #2A3038;border-radius:8px;background:#12161a;color:#E8ECEF;"
    "text-align:left;cursor:pointer}"
    "</style></head><body>"
    "<h1>moss-box 配网</h1>"
    "<div class=\"sub\">1) 手机连上屏幕上显示的热点（名字和密码都在屏幕上）<br>"
    "2) 连上后浏览器会自动打开本页；打不开就手动访问 http://192.168.4.1<br>"
    "3) 填 Wi-Fi 和服务器地址，点保存，设备重启后自己连后台</div>"
    "<div class=\"tip\">"
    "屏幕旋转 / 反色 / 色彩序 / 灯珠色序 / 亮度 在后台「显示与灯珠」里改，不用在这里设。"
    "</div>"
    "<form method=\"POST\" action=\"/save\">"
    "<label>附近的 Wi-Fi（正在自动扫描）</label>"
    "<div id=\"apList\" style=\"margin-top:6px\"></div>"
    "<label for=\"ssid\">Wi-Fi 名称 (SSID)</label>"
    "<input id=\"ssid\" name=\"ssid\" placeholder=\"点上面的扫描结果，或手动输入\" required>"
    "<label for=\"pass\">Wi-Fi 密码</label>"
    "<input id=\"pass\" name=\"pass\" type=\"password\" placeholder=\"无密码请留空\">"
    "<label for=\"host\">后台服务器地址</label>"
    "<input id=\"host\" name=\"host\" placeholder=\"例如 192.168.31.193:18861\" required>"
    "<div class=\"hint\">填运行后台那台电脑的局域网 IP。端口可以一起写，不写就用默认 18861。</div>"
    "<button type=\"submit\" class=\"submit-btn\">保存并重启设备</button>"
    "</form>"
    "<script>"
    "function mbRenderAps(aps){"
    "var el=document.getElementById('apList');"
    "el.innerHTML='';"
    "if(!aps||!aps.length){"
    "el.innerHTML='<div style=\"color:#8A94A0;padding:8px 0;font-size:14px\">未发现可用 2.4G 热点 "
    "<a href=\"javascript:mbScanWifi()\" style=\"color:#6B9E78;margin-left:8px\">重试</a></div>';"
    "return;"
    "}"
    "aps.forEach(function(ap){"
    "var b=document.createElement('button');"
    "b.type='button';"
    "b.className='apbtn';"
    "b.textContent=ap.ssid+'  ('+ap.rssi+' dBm)'+(ap.secured?'  🔒':'');"
    "b.onclick=function(){"
    "document.getElementById('ssid').value=ap.ssid;"
    "document.getElementById('pass').focus();"
    "};"
    "el.appendChild(b);"
    "});"
    "var rf=document.createElement('div');"
    "rf.style.cssText='text-align:right;margin-top:6px;';"
    "rf.innerHTML='<a href=\"javascript:mbScanWifi()\" style=\"font-size:13px;color:#6B9E78;text-decoration:none\">重新搜索</a>';"
    "el.appendChild(rf);"
    "}"
    "function mbScanWifi(){"
    "var el=document.getElementById('apList');"
    "el.innerHTML='<div style=\"color:#8A94A0;padding:8px 0;font-size:14px\">正在搜索 Wi-Fi...</div>';"
    "fetch('/scan').then(function(r){return r.json();}).then(function(d){"
    "if(d.error){el.innerHTML='<div style=\"color:#e06c6c;padding:8px 0;font-size:14px\">扫描失败：'+d.error+"
    " <a href=\"javascript:mbScanWifi()\" style=\"color:#6B9E78;margin-left:8px\">重试</a></div>';return;}"
    "mbRenderAps(d.aps);"
    "}).catch(function(){el.innerHTML='<div style=\"color:#e06c6c;padding:8px 0;font-size:14px\">请求超时 "
    "<a href=\"javascript:mbScanWifi()\" style=\"color:#6B9E78;margin-left:8px\">重试</a></div>';});"
    "}"
    "window.onload=function(){mbScanWifi();};"
    "</script></body></html>";

static const char SAVED_HTML[] =
    "<!DOCTYPE html><html lang=\"zh-CN\"><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>已保存</title><style>"
    "body{font-family:-apple-system,system-ui,sans-serif;padding:32px;"
    "background:#0F1115;color:#E8ECEF;text-align:center}"
    "h1{font-size:20px}p{color:#8A94A0;font-size:14px;line-height:1.7}"
    "</style></head><body>"
    "<h1>配置已保存</h1>"
    "<p>设备正在重启并连接 Wi-Fi 与后台。<br>屏幕上会显示当前状态。</p>"
    "</body></html>";

static void url_decode(char *s)
{
    char *out = s;
    for (char *in = s; *in; in++) {
        if (*in == '+') {
            *out++ = ' ';
        } else if (*in == '%' && in[1] && in[2]) {
            int hi = in[1], lo = in[2];
            int v = 0;
            if (hi >= '0' && hi <= '9') v = hi - '0';
            else if (hi >= 'a' && hi <= 'f') v = hi - 'a' + 10;
            else if (hi >= 'A' && hi <= 'F') v = hi - 'A' + 10;
            else { *out++ = *in; continue; }
            v <<= 4;
            if (lo >= '0' && lo <= '9') v |= lo - '0';
            else if (lo >= 'a' && lo <= 'f') v |= lo - 'a' + 10;
            else if (lo >= 'A' && lo <= 'F') v |= lo - 'A' + 10;
            else { *out++ = *in; continue; }
            *out++ = (char)v;
            in += 2;
        } else {
            *out++ = *in;
        }
    }
    *out = 0;
}

static int form_get(const char *body, const char *key, char *out, size_t len)
{
    size_t klen = strlen(key);
    const char *p = body;
    while (p && *p) {
        if (strncmp(p, key, klen) == 0 && p[klen] == '=') {
            const char *v = p + klen + 1;
            const char *amp = strchr(v, '&');
            size_t n = amp ? (size_t)(amp - v) : strlen(v);
            if (n >= len) n = len - 1;
            memcpy(out, v, n);
            out[n] = 0;
            url_decode(out);
            return 1;
        }
        p = strchr(p, '&');
        if (p) p++;
    }
    out[0] = 0;
    return 0;
}

static esp_err_t root_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr(req, SETUP_HTML);
    return ESP_OK;
}

static esp_err_t status_handler(httpd_req_t *req)
{
    char json[256];
    char ip[16];
    provision_get_ip(ip, sizeof(ip));
    snprintf(json, sizeof(json),
             "{\"state\":\"%s\",\"ip\":\"%s\",\"error\":\"%s\"}",
             provision_state_name(), ip, provision_last_error());
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json);
    return ESP_OK;
}

static esp_err_t save_handler(httpd_req_t *req)
{
    char body[512];
    int total = 0;

    while (total < (int)sizeof(body) - 1) {
        int n = httpd_req_recv(req, body + total, sizeof(body) - 1 - total);
        if (n <= 0) {
            if (n == 0) break;
            if (total == 0) {
                httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "read failed");
                return ESP_FAIL;
            }
            break;
        }
        total += n;
    }
    body[total] = 0;

    char ssid[PROV_SSID_MAX] = {0};
    char pass[PROV_PASS_MAX] = {0};
    char host[PROV_HOST_MAX] = {0};

    if (!form_get(body, "ssid", ssid, sizeof(ssid)) || ssid[0] == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "ssid required");
        return ESP_FAIL;
    }
    form_get(body, "pass", pass, sizeof(pass));
    if (!form_get(body, "host", host, sizeof(host)) || host[0] == 0) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "server address required");
        return ESP_FAIL;
    }

    esp_err_t err = provision_save_credentials(ssid, pass, host);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "save credentials failed: %s", esp_err_to_name(err));
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "save failed");
        return ESP_FAIL;
    }

    ESP_LOGI(TAG, "credentials saved, restarting -> %s", host);
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_sendstr(req, SAVED_HTML);

    vTaskDelay(pdMS_TO_TICKS(600));
    esp_restart();
    return ESP_OK;
}

static esp_err_t captive_handler(httpd_req_t *req)
{
    httpd_resp_set_status(req, "302 Found");
    httpd_resp_set_hdr(req, "Location", "http://" AP_IP "/");
    httpd_resp_sendstr(req, "");
    return ESP_OK;
}

static size_t json_escape(const char *in, char *out, size_t out_len)
{
    size_t o = 0;
    const unsigned char *p = (const unsigned char *)in;
    while (*p && o + 4 < out_len) {
        unsigned char c = *p;
        if (c == '"' || c == '\\') {
            out[o++] = '\\';
            out[o++] = (char)c;
            p++;
        } else if (c < 0x20) {
            out[o++] = ' ';
            p++;
        } else if (c < 0x80) {
            out[o++] = (char)c;
            p++;
        } else {
            out[o++] = '?';
            p++;
        }
    }
    out[o] = 0;
    return o;
}

static esp_err_t scan_handler(httpd_req_t *req)
{
    static prov_ap_t aps[PROV_AP_MAX];
    int n = provision_scan_wifi(aps, PROV_AP_MAX);

    httpd_resp_set_type(req, "application/json");
    if (n < 0) {
        char esc[96];
        char msg[160];
        json_escape(s_scan_error[0] ? s_scan_error : "scan failed", esc, sizeof(esc));
        snprintf(msg, sizeof(msg), "{\"aps\":[],\"error\":\"%s\"}", esc);
        httpd_resp_sendstr(req, msg);
        return ESP_OK;
    }

    size_t cap = 256 + (size_t)n * 128;
    char *buf = malloc(cap);
    if (!buf) {
        httpd_resp_sendstr(req, "{\"aps\":[],\"error\":\"out of memory\"}");
        return ESP_OK;
    }

    size_t o = 0;
    int w = snprintf(buf, cap, "{\"aps\":[");
    if (w > 0) o += (size_t)w;
    for (int i = 0; i < n && o + 128 < cap; i++) {
        char name[PROV_SSID_MAX * 2];
        json_escape(aps[i].ssid, name, sizeof(name));
        w = snprintf(buf + o, cap - o, "%s{\"ssid\":\"%s\",\"rssi\":%d,\"secured\":%s}",
                     i ? "," : "", name, aps[i].rssi,
                     aps[i].secured ? "true" : "false");
        if (w < 0) break;
        o += (size_t)w;
    }
    if (o + 2 < cap) {
        w = snprintf(buf + o, cap - o, "]}");
        if (w > 0) o += (size_t)w;
    }
    buf[cap - 1] = 0;

    httpd_resp_sendstr(req, buf);
    free(buf);
    return ESP_OK;
}

static esp_err_t http_start(void)
{
    if (s_http) return ESP_OK;

    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.server_port = 80;
    cfg.ctrl_port += 1;
    cfg.max_uri_handlers = 16;
    cfg.lru_purge_enable = true;
    /* /scan 会阻塞最多 10 秒（等 SCAN_DONE）—— 给它多留点 worker */
    cfg.max_open_sockets = 4;

    esp_err_t err = httpd_start(&s_http, &cfg);
    if (err != ESP_OK) return err;

    httpd_uri_t u_root = { .uri = "/", .method = HTTP_GET, .handler = root_handler };
    httpd_uri_t u_save = { .uri = "/save", .method = HTTP_POST, .handler = save_handler };
    httpd_uri_t u_scan = { .uri = "/scan", .method = HTTP_GET, .handler = scan_handler };
    httpd_uri_t u_status = { .uri = "/status", .method = HTTP_GET, .handler = status_handler };
    httpd_register_uri_handler(s_http, &u_root);
    httpd_register_uri_handler(s_http, &u_save);
    httpd_register_uri_handler(s_http, &u_scan);
    httpd_register_uri_handler(s_http, &u_status);

    static const char *const captive_uris[] = {
        "/generate_204", "/gen_204", "/ncsi.txt", "/connecttest.txt",
        "/hotspot-detect.html", "/canonical.html", "/success.txt",
        "/library/test/success.html", "/redirect",
    };
    for (size_t i = 0; i < sizeof(captive_uris) / sizeof(captive_uris[0]); i++) {
        httpd_uri_t u = {
            .uri = captive_uris[i], .method = HTTP_GET, .handler = captive_handler,
        };
        httpd_register_uri_handler(s_http, &u);
    }
    return ESP_OK;
}
/* ---------------- 迷你 DNS：所有域名都答 192.168.4.1 ----------------
   手机连上「无外网」的热点会去探测 connectivitycheck.gstatic.com 之类的主机；
   没有 DNS 就解析失败 → captive portal 弹不出来 → 用户只能手动输 IP。
   这里起一个 UDP:53，把任何 A 查询都答成 192.168.4.1。 */
#define DNS_PORT 53

static void dns_task(void *arg)
{
    (void)arg;
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock < 0) {
        ESP_LOGE(TAG, "dns socket failed");
        vTaskDelete(NULL);
        return;
    }
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons(DNS_PORT);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        ESP_LOGE(TAG, "dns bind failed");
        close(sock);
        vTaskDelete(NULL);
        return;
    }
    ESP_LOGI(TAG, "dns responder on :%d", DNS_PORT);

    uint8_t buf[512];
    uint8_t resp[600];
    while (1) {
        struct sockaddr_in from;
        socklen_t fromlen = sizeof(from);
        int len = recvfrom(sock, buf, sizeof(buf), 0,
                           (struct sockaddr *)&from, &fromlen);
        if (len < 12 || len > (int)sizeof(buf) - 8) continue;

        /* 找 QNAME 的结束位置（0 结尾），后面是 QTYPE(2) + QCLASS(2) */
        int qend = 12;
        while (qend < len && buf[qend] != 0) qend += buf[qend] + 1;
        qend += 1;
        if (qend + 4 > len) continue;
        uint16_t qtype = (uint16_t)((buf[qend] << 8) | buf[qend + 1]);
        if (qtype != 1 && qtype != 255) continue;   /* 只答 A / ANY */

        int qlen = qend + 4 - 12;
        memcpy(resp, buf, 12);
        resp[2] = 0x81;   /* QR=1, RD=1 */
        resp[3] = 0x80;   /* RA=1, RCODE=0 */
        resp[6] = 0; resp[7] = 1;    /* ANCOUNT = 1 */
        resp[8] = 0; resp[9] = 0;
        resp[10] = 0; resp[11] = 0;
        memcpy(resp + 12, buf + 12, (size_t)qlen);
        int o = 12 + qlen;
        resp[o++] = 0xC0; resp[o++] = 0x0C;   /* 名字指针回指问题 */
        resp[o++] = 0x00; resp[o++] = 0x01;   /* TYPE  = A */
        resp[o++] = 0x00; resp[o++] = 0x01;   /* CLASS = IN */
        resp[o++] = 0x00; resp[o++] = 0x00;   /* TTL = 60 */
        resp[o++] = 0x00; resp[o++] = 0x3C;
        resp[o++] = 0x00; resp[o++] = 0x04;   /* RDLENGTH = 4 */
        resp[o++] = 192; resp[o++] = 168; resp[o++] = 4; resp[o++] = 1;

        sendto(sock, resp, (size_t)o, 0, (struct sockaddr *)&from, fromlen);
    }
}


/* ---------------- Wi-Fi 事件 ---------------- */

static void sta_retry_cb(void *arg)
{
    (void)arg;
    if (s_wifi_started && !s_provisioning) {
        esp_wifi_connect();
    }
}

static void schedule_sta_retry(void)
{
    if (!s_retry_timer) {
        esp_timer_create_args_t args = {
            .callback = sta_retry_cb,
            .name = "wifi_retry",
        };
        ESP_ERROR_CHECK(esp_timer_create(&args, &s_retry_timer));
    }
    esp_timer_stop(s_retry_timer);
    esp_timer_start_once(s_retry_timer, STA_RETRY_DELAY_US);
}

static void ap_fallback_cb(void *arg)
{
    (void)arg;
    esp_err_t err = provision_start_ap();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "fallback to ap failed: %s", esp_err_to_name(err));
    }
}

static void schedule_ap_fallback(void)
{
    if (!s_ap_timer) {
        esp_timer_create_args_t args = {
            .callback = ap_fallback_cb,
            .name = "wifi_ap_fb",
        };
        ESP_ERROR_CHECK(esp_timer_create(&args, &s_ap_timer));
    }
    esp_timer_stop(s_ap_timer);
    esp_timer_start_once(s_ap_timer, 0);
}

static void connect_timeout_cb(void *arg)
{
    (void)arg;
    if (s_state == PROV_ST_CONNECTING) {
        ESP_LOGW(TAG, "connect timeout, resetting sta");
        esp_wifi_disconnect();
    }
}

static void connect_timeout_start(void)
{
    if (!s_connect_timer) {
        esp_timer_create_args_t args = {
            .callback = connect_timeout_cb,
            .name = "wifi_conn_to",
        };
        ESP_ERROR_CHECK(esp_timer_create(&args, &s_connect_timer));
    }
    esp_timer_stop(s_connect_timer);
    esp_timer_start_once(s_connect_timer, STA_CONNECT_TIMEOUT_US);
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;

    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (!s_provisioning) {
            esp_wifi_connect();
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_SCAN_DONE) {
        uint16_t count = 0;
        if (esp_wifi_scan_get_ap_num(&count) == ESP_OK && count > 0) {
            wifi_ap_record_t *recs = calloc(count, sizeof(wifi_ap_record_t));
            if (!recs) {
                esp_wifi_clear_ap_list();
            } else {
                uint16_t want = count;
                if (esp_wifi_scan_get_ap_records(&want, recs) == ESP_OK) {
                    s_scan_count = collect_aps(recs, want, s_scan_aps, PROV_AP_MAX);
                } else {
                    esp_wifi_clear_ap_list();
                }
                free(recs);
            }
        } else {
            esp_wifi_clear_ap_list();
        }
        if (s_scan_sem) xSemaphoreGive(s_scan_sem);
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *dev =
            (const wifi_event_sta_disconnected_t *)data;

        if (s_provisioning) {
            ESP_LOGI(TAG, "sta dropped in setup mode: %s",
                     disconnect_reason_text(dev->reason));
            return;
        }

        snprintf(s_last_error, sizeof(s_last_error), "%s",
                 disconnect_reason_text(dev->reason));
        s_fail_count++;
        ESP_LOGW(TAG, "wifi disconnected (fail %d, reason %d: %s)",
                 s_fail_count, dev->reason, s_last_error);
        set_state(PROV_ST_FAILED, s_last_error);
        if (s_fail_count < STA_MAX_RETRY) {
            schedule_sta_retry();
        } else {
            /* 连不上就退回配网 AP，但**凭据不清** —— 用户在页面上改完再存一次就行 */
            ESP_LOGE(TAG, "too many failures, falling back to AP setup");
            s_fail_count = 0;
            schedule_ap_fallback();
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        snprintf(s_ip, sizeof(s_ip), IPSTR, IP2STR(&ev->ip_info.ip));
        s_fail_count = 0;
        s_last_error[0] = 0;
        ESP_LOGI(TAG, "got ip %s", s_ip);
        if (s_connect_timer) esp_timer_stop(s_connect_timer);
        set_state(PROV_ST_CONNECTED, s_ip);
        if (s_ip_sem) xSemaphoreGive(s_ip_sem);
    }
}


/* ---------------- 对外接口 ---------------- */

esp_err_t provision_init(prov_state_cb_t cb)
{
    s_cb = cb;

    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());

    s_ip_sem = xSemaphoreCreateCounting(1, 0);
    ESP_ERROR_CHECK(s_ip_sem ? ESP_OK : ESP_ERR_NO_MEM);
    s_scan_sem = xSemaphoreCreateCounting(1, 0);
    ESP_ERROR_CHECK(s_scan_sem ? ESP_OK : ESP_ERR_NO_MEM);

    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID,
                                                wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP,
                                                wifi_event_handler, NULL));

    /* 模式只在这里设一次（APSTA），之后只切 config，不碰 mode */
    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
    return ESP_OK;
}

esp_err_t provision_start_ap(void)
{
    s_provisioning = true;

    char ssid[32];
    char pass[16];
    provision_get_ap_ssid(ssid, sizeof(ssid));
    provision_get_ap_pass(pass, sizeof(pass));

    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    copy_str((char *)wc.ap.ssid, sizeof(wc.ap.ssid), ssid);
    wc.ap.ssid_len = (uint8_t)strlen(ssid);
    wc.ap.channel = 1;
    copy_str((char *)wc.ap.password, sizeof(wc.ap.password), pass);
    wc.ap.max_connection = AP_MAX_CONN;
    wc.ap.authmode = WIFI_AUTH_WPA2_PSK;

    esp_err_t err = esp_wifi_set_mode(WIFI_MODE_APSTA);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set mode failed: %s", esp_err_to_name(err));
        return err;
    }
    err = esp_wifi_set_config(WIFI_IF_AP, &wc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set ap config failed: %s", esp_err_to_name(err));
        return err;
    }
    if (!s_wifi_started) {
        err = esp_wifi_start();
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "wifi start failed: %s", esp_err_to_name(err));
            return err;
        }
        s_wifi_started = true;
    }

    /* 配网期间 STA 不要连着：它一换信道，AP 信标就断，手机会掉线。 */
    if (s_has_creds) {
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) {
            esp_wifi_disconnect();
        }
    }

    err = http_start();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "http server start failed: %s", esp_err_to_name(err));
        return err;
    }

    if (!s_ap_started) {
        xTaskCreate(dns_task, "dns", 3072, NULL, 3, NULL);
    }

    s_ap_started = true;
    ESP_LOGI(TAG, "AP ready: ssid=%s pass=%s ip=%s", ssid, pass, AP_IP);
    set_state(PROV_ST_AP, ssid);
    return ESP_OK;
}

esp_err_t provision_start_sta(const char *ssid, const char *pass)
{
    if (!ssid || !ssid[0]) return ESP_ERR_INVALID_ARG;

    wifi_config_t wc;
    memset(&wc, 0, sizeof(wc));
    copy_str((char *)wc.sta.ssid, sizeof(wc.sta.ssid), ssid);
    copy_str((char *)wc.sta.password, sizeof(wc.sta.password), pass ? pass : "");
    if (pass && pass[0]) {
        wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    } else {
        wc.sta.threshold.authmode = WIFI_AUTH_OPEN;
    }

    s_fail_count = 0;
    s_provisioning = false;
    set_state(PROV_ST_CONNECTING, ssid);

    if (!s_ap_started) {
        esp_err_t err = esp_wifi_set_mode(WIFI_MODE_STA);
        if (err != ESP_OK) {
            ESP_LOGE(TAG, "set mode failed: %s", esp_err_to_name(err));
            return err;
        }
    }
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "set sta config failed: %s", esp_err_to_name(err));
        return err;
    }
    if (!s_wifi_started) {
        err = esp_wifi_start();
        if (err != ESP_OK) return err;
        s_wifi_started = true;
    }
    /* 显式触发一次连接，不靠事件等 */
    esp_wifi_connect();

    connect_timeout_start();
    return ESP_OK;
}

esp_err_t provision_wait_for_ip(uint32_t timeout_ms)
{
    if (!s_ip_sem) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_ip_sem, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return ESP_ERR_TIMEOUT;
    }
    return ESP_OK;
}
