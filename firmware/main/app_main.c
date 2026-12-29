/*
 * moss-box 固件主程序（ESP-IDF）
 *
 * 启动流程：
 *   NVS → 显示/灯带 → 有凭据？
 *     有 → 连 Wi-Fi（事件驱动，失败自动重试）→ 拿到 IP → 连后台 WS
 *     无 → 起热点 + HTTP 配网页（屏幕上显示热点名和密码）
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "nvs_flash.h"

#include "config.h"
#include "display.h"
#include "screen_text.h"
#include "leds.h"
#include "button.h"
#include "settings.h"
#include "provision.h"
#include "ws_client.h"

static const char *TAG = "moss";

static dev_settings_t s_settings;
static prov_state_t   s_prov_state = PROV_ST_IDLE;
static char           s_ap_ssid[32];
static char           s_ap_pass[16];
static prov_creds_t   s_creds;
static bool           s_have_creds = false;
static volatile bool  s_have_frame = false;

static void on_prov_state(prov_state_t st, const char *msg)
{
    (void)msg;
    s_prov_state = st;
}

static int json_int(const char *js, const char *key, int def)
{
    char pat[24];
    snprintf(pat, sizeof(pat), "\"%s\":", key);
    const char *p = strstr(js, pat);
    if (!p) return def;
    p += strlen(pat);
    while (*p == ' ') p++;
    if (*p != '-' && (*p < '0' || *p > '9')) return def;
    return atoi(p);
}

/* 服务端推来的 cfg：旋转/反色/色彩序/灯珠 —— 立即生效并落 NVS */
static void on_ws_text(const char *json)
{
    if (!json || !strstr(json, "\"cfg\"")) return;
    dev_settings_t s = s_settings;
    s.rot = json_int(json, "rot", s.rot);
    s.invert = json_int(json, "inv", s.invert) ? 1 : 0;
    s.rgbOrder = json_int(json, "rgb", s.rgbOrder) ? 1 : 0;
    s.ledBrightness = json_int(json, "ledbrt", s.ledBrightness);
    if (strstr(json, "\"ledord\":\"GRB\"")) s.ledOrder = 1;
    else if (strstr(json, "\"ledord\":\"RGB\"")) s.ledOrder = 0;
    if (s.rot > 3) s.rot = 1;
    if (s.ledBrightness < 1) s.ledBrightness = 1;
    s_settings = s;
    settings_save(&s);
    display_set_rotation(s.rot);
    display_set_invert(s.invert);
    display_set_rgb_order(s.rgbOrder);
    leds_set_order_grb(s.ledOrder);
    leds_set_brightness(s.ledBrightness);
    ESP_LOGI(TAG, "cfg applied: rot=%d inv=%d rgb=%d ledord=%s brt=%d",
             s.rot, s.invert, s.rgbOrder, s.ledOrder ? "GRB" : "RGB", s.ledBrightness);
}

static void on_button(btn_event_t ev)
{
    if (ev == BTN_EV_SETUP) {
        /* 长按 5s：清掉 Wi-Fi 凭据后重启 → 直接进配网 */
        ESP_LOGW(TAG, "hold 5s -> clear credentials and restart");
        provision_clear_credentials();
        vTaskDelay(pdMS_TO_TICKS(200));
        esp_restart();
        return;
    }
    const char *act = (ev == BTN_EV_SINGLE) ? "single_click"
                    : (ev == BTN_EV_DOUBLE) ? "double_click" : "long_press";
    char msg[64];
    snprintf(msg, sizeof(msg), "{\"event\":\"button\",\"action\":\"%s\"}", act);
    ws_client_send_text(msg);
}

static void draw_status_screen(void)
{
    char line[64];
    display_clear(0x0000);
    switch (s_prov_state) {
    case PROV_ST_AP:
        screen_text_draw_centered("moss-box setup", 16, 0x07FF, 2);
        snprintf(line, sizeof(line), "SSID: %s", s_ap_ssid);
        screen_text_draw_centered(line, 60, 0xFFFF, 1);
        snprintf(line, sizeof(line), "PASS: %s", s_ap_pass);
        screen_text_draw_centered(line, 80, 0xFFFF, 1);
        screen_text_draw_centered("http://192.168.4.1", 110, 0x07FF, 1);
        break;
    case PROV_ST_CONNECTING:
        screen_text_draw_centered("connecting...", 40, 0xFFFF, 2);
        snprintf(line, sizeof(line), "%s", s_creds.ssid);
        screen_text_draw_centered(line, 80, 0x8A94A0, 1);
        break;
    case PROV_ST_CONNECTED:
        screen_text_draw_centered("online", 40, 0x07FF, 2);
        {
            char ip[16];
            provision_get_ip(ip, sizeof(ip));
            snprintf(line, sizeof(line), "%s", ip);
        }
        screen_text_draw_centered(line, 80, 0xFFFF, 1);
        break;
    case PROV_ST_FAILED:
        screen_text_draw_centered("wifi failed", 40, 0xF800, 2);
        screen_text_draw_centered(provision_last_error(), 80, 0xFFFF, 1);
        break;
    default:
        screen_text_draw_centered("starting...", 40, 0xFFFF, 2);
        break;
    }
}

static void screen_task(void *arg)
{
    (void)arg;
    uint8_t *frame = malloc(FRAME_MAX_BYTES);
    if (!frame) {
        ESP_LOGE(TAG, "no mem for frame buffer");
        vTaskDelete(NULL);
        return;
    }
    uint32_t last_status = 0;
    while (1) {
        size_t len = 0;
        if (ws_client_take_frame(frame, FRAME_MAX_BYTES, &len, pdMS_TO_TICKS(200))) {
            if (len > PROTO_HEADER_LEN) {
                uint32_t ms = 0;
                display_draw_jpeg(frame + PROTO_HEADER_LEN, len - PROTO_HEADER_LEN, &ms);
                display_set_backlight(frame[0]);
                leds_set(frame + 1);
            }
            s_have_frame = true;
            ws_client_send_text("{\"event\":\"ack\"}");
            continue;
        }
        if (!s_have_frame) {
            uint32_t now = esp_timer_get_time() / 1000;
            if (now - last_status > 800) {
                last_status = now;
                draw_status_screen();
            }
        }
    }
}

static void connect_task(void *arg)
{
    (void)arg;
    while (1) {
        if (s_have_creds) {
            if (provision_wait_for_ip(30000) == ESP_OK) {
                uint16_t port = s_creds.port ? s_creds.port : PROV_DEFAULT_PORT;
                ESP_LOGI(TAG, "got ip, connecting ws to %s:%u", s_creds.host, port);
                if (ws_client_init(s_creds.host, port, on_ws_text) == ESP_OK) {
                    vTaskDelete(NULL);
                    return;
                }
            }
            /* 没拿到 IP：Wi-Fi 事件处理器会自己退避重连，这里等下一轮 */
        }
        vTaskDelay(pdMS_TO_TICKS(2000));
    }
}

void app_main(void)
{
    esp_err_t err = nvs_flash_init();
    if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(err);

    settings_load(&s_settings);
    ESP_ERROR_CHECK(display_init());
    display_set_rotation(s_settings.rot);
    display_set_invert(s_settings.invert);
    display_set_rgb_order(s_settings.rgbOrder);
    display_set_backlight(200);
    ESP_ERROR_CHECK(leds_init());
    leds_set_order_grb(s_settings.ledOrder);
    leds_set_brightness(s_settings.ledBrightness);
    btn_init(on_button);

    ESP_ERROR_CHECK(provision_init(on_prov_state));
    provision_get_ap_ssid(s_ap_ssid, sizeof(s_ap_ssid));
    provision_get_ap_pass(s_ap_pass, sizeof(s_ap_pass));

    provision_load_credentials(&s_creds, &s_have_creds);
    if (!s_have_creds) {
        ESP_LOGI(TAG, "no credentials -> setup mode");
        ESP_ERROR_CHECK(provision_start_ap());
    } else {
        ESP_LOGI(TAG, "connecting to ssid=%s host=%s", s_creds.ssid, s_creds.host);
        ESP_ERROR_CHECK(provision_start_sta(s_creds.ssid, s_creds.pass));
    }

    xTaskCreate(screen_task, "screen", 4096, NULL, 4, NULL);
    xTaskCreate(connect_task, "conn", 4096, NULL, 4, NULL);

    ESP_LOGI(TAG, "running, fw %s", FW_VERSION);
}
