#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_log.h"
#include "esp_websocket_client.h"

#include "ws_client.h"
#include "config.h"

static const char *TAG = "ws";

static esp_websocket_client_handle_t s_cli;
static ws_text_cb_t s_text_cb;
static volatile bool s_connected = false;

/* 单帧缓冲区：服务端背压，同时只有一帧在飞 */
static uint8_t s_frame[FRAME_MAX_BYTES];
static volatile size_t s_frame_len = 0;
static volatile bool s_frame_ready = false;
static SemaphoreHandle_t s_frame_sem;

static void ws_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    esp_websocket_event_data_t *ed = (esp_websocket_event_data_t *)data;

    switch (id) {
    case ESP_EVENT_WEBSOCKET_CONNECTED: {
        s_connected = true;
        ESP_LOGI(TAG, "connected");
        char hello[64];
        snprintf(hello, sizeof(hello), "{\"event\":\"hello\",\"fw\":\"%s\"}", FW_VERSION);
        esp_websocket_client_send_text(s_cli, hello, strlen(hello), pdMS_TO_TICKS(1000));
        break;
    }
    case ESP_EVENT_WEBSOCKET_DISCONNECTED:
        s_connected = false;
        s_frame_ready = false;
        ESP_LOGW(TAG, "disconnected");
        break;
    case ESP_EVENT_WEBSOCKET_BIN_DATA: {
        if (!ed || !ed->data) break;
        size_t off = ed->payload_offset;
        size_t chunk = ed->data_len;
        size_t total = ed->payload_len;
        if (off + chunk > FRAME_MAX_BYTES) {
            ESP_LOGE(TAG, "frame too big: %u", (unsigned)total);
            break;
        }
        memcpy(s_frame + off, ed->data, chunk);
        if (off + chunk >= total) {
            s_frame_len = total;
            s_frame_ready = true;
            if (s_frame_sem) xSemaphoreGive(s_frame_sem);
        }
        break;
    }
    case ESP_EVENT_WEBSOCKET_TEXT_DATA:
        if (!ed || !ed->data || !s_text_cb) break;
        if (ed->data_len >= ed->payload_len && ed->payload_len > 0) {
            char buf[512];
            size_t n = ed->payload_len;
            if (n >= sizeof(buf)) n = sizeof(buf) - 1;
            memcpy(buf, ed->data, n);
            buf[n] = 0;
            s_text_cb(buf);
        }
        break;
    default:
        break;
    }
}

esp_err_t ws_client_init(const char *host, uint16_t port, ws_text_cb_t cb)
{
    if (!host || !host[0]) return ESP_ERR_INVALID_ARG;
    s_text_cb = cb;

    if (!s_frame_sem) {
        s_frame_sem = xSemaphoreCreateCounting(1, 0);
        if (!s_frame_sem) return ESP_ERR_NO_MEM;
    }

    char uri[128];
    snprintf(uri, sizeof(uri), "ws://%s:%u%s", host, (unsigned)port, WS_PATH);

    esp_websocket_client_config_t cfg = {
        .uri = uri,
        .buffer_size = FRAME_MAX_BYTES,
        .task_stack_size = 4096,
        .network_timeout_ms = 10000,
        .reconnect_timeout_ms = 3000,
    };

    s_cli = esp_websocket_client_init(&cfg);
    if (!s_cli) return ESP_FAIL;

    esp_websocket_register_events(s_cli, ESP_EVENT_WEBSOCKET_EVENT_ANY,
                                 ws_event_handler, NULL);
    esp_websocket_client_start(s_cli);
    ESP_LOGI(TAG, "client started: %s", uri);
    return ESP_OK;
}

bool ws_client_connected(void) { return s_connected; }

bool ws_client_send_text(const char *s)
{
    if (!s_cli || !s_connected || !s) return false;
    return esp_websocket_client_send_text(s_cli, s, strlen(s),
                                          pdMS_TO_TICKS(1000)) > 0;
}

bool ws_client_take_frame(uint8_t *dst, size_t cap, size_t *len, uint32_t timeout_ms)
{
    if (!dst || cap < FRAME_MAX_BYTES) return false;
    if (!s_frame_sem) return false;
    if (!s_frame_ready) {
        xSemaphoreTake(s_frame_sem, pdMS_TO_TICKS(timeout_ms));
    }
    if (!s_frame_ready) return false;
    size_t n = s_frame_len;
    if (n > cap) n = cap;
    memcpy(dst, s_frame, n);
    if (len) *len = n;
    s_frame_ready = false;
    return true;
}
