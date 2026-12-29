/*
 * moss-box Wi-Fi 配网（SoftAP + HTTP 配网页）—— 纯 ESP-IDF 实现
 *
 * 为什么要重写（0.2.0）：
 *   之前这层是 Arduino 封装的 WiFi.mode() / WiFi.disconnect() / WiFi.softAP()，
 *   语义随 core 版本变（disconnect(true) 在 core 3.x = STA.end()，直接把 STA 拆了），
 *   扫描用 available() 判断在线（它其实是「有没有字节可读」），
 *   platform 又没锁版本 —— 三个坑叠在一起，配网怎么改都不对。
 *
 * 现在：只用 esp_wifi_* 原生 API，模式一次设定，事件驱动。
 * 结构照 ai-agent-pet/firmware/main/provision.c（已实机验证），
 * 改动：凭据字段/端口/页面文案按 moss-box 来；热点加 WPA2 密码（MAC 派生，屏幕显示）；
 *       加 captive portal + 迷你 DNS（手机连上热点自动弹配网页）。
 *
 * 凭据存 NVS（namespace "mossbox"，key 与 Arduino 版一致 → 换固件不丢设置）。
 */
#ifndef MOSSBOX_PROVISION_H
#define MOSSBOX_PROVISION_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"

#define PROV_SSID_MAX 33
#define PROV_PASS_MAX 65
#define PROV_HOST_MAX 64

/* 一次扫描最多返回多少个热点 */
#define PROV_AP_MAX 16

typedef struct {
    char ssid[PROV_SSID_MAX];
    char pass[PROV_PASS_MAX];
    char host[PROV_HOST_MAX];   /* 只存主机名/IP，不含端口 */
    uint16_t port;              /* 0 = 用默认端口 */
} prov_creds_t;

typedef struct {
    char ssid[PROV_SSID_MAX];
    int  rssi;
    bool secured;
} prov_ap_t;

typedef enum {
    PROV_ST_IDLE = 0,
    PROV_ST_AP,           /* 配网模式：AP + HTTP 已起 */
    PROV_ST_CONNECTING,   /* 正在连 Wi-Fi */
    PROV_ST_CONNECTED,    /* 连上了，拿到 IP */
    PROV_ST_FAILED,       /* 连不上 */
} prov_state_t;

/* 状态回调：设备端靠它更新屏幕上的提示字 */
typedef void (*prov_state_cb_t)(prov_state_t st, const char *msg);

esp_err_t provision_init(prov_state_cb_t cb);
esp_err_t provision_load_credentials(prov_creds_t *out, bool *found);
esp_err_t provision_save_credentials(const char *ssid, const char *pass, const char *host);
esp_err_t provision_clear_credentials(void);

esp_err_t provision_start_ap(void);
esp_err_t provision_start_sta(const char *ssid, const char *pass);
esp_err_t provision_wait_for_ip(uint32_t timeout_ms);

void provision_get_ap_ssid(char *buf, size_t len);
void provision_get_ap_pass(char *buf, size_t len);
void provision_get_ip(char *buf, size_t len);

int  provision_fail_count(void);
bool provision_has_credentials(void);
const char *provision_last_error(void);
const char *provision_state_name(void);

/* 扫描附近 2.4GHz Wi-Fi（写进 out，按信号降序）。
   返回 -1 = 扫描失败（原因见 provision_scan_error）；0 = 附近没热点（不是错误）。
   扫描期间不动 STA —— 断开会让射频离开 home channel，AP+STA 下手机的连接被拉走。 */
int  provision_scan_wifi(prov_ap_t *out, int max);
const char *provision_scan_error(void);

#endif /* MOSSBOX_PROVISION_H */
