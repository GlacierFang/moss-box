/*
 * WebSocket 客户端（esp_websocket_client）
 *
 * 协议（和旧 Arduino 版保持一致，后台不用改）：
 *   设备 -> 服务端：文本 {"event":"hello","fw":"0.2.0"}
 *                    文本 {"event":"ack"}（画完一帧）
 *                    文本 {"event":"button","action":"single_click"}
 *   服务端 -> 设备：二进制帧 = 19 字节头(1 背光 + 6xRGB) + JPEG
 *                    文本 {"type":"cfg", rot/inv/rgb/ledord/ledbrt}
 *
 * 背压：服务端发一帧就等一个 ack，所以同时只有一帧在飞 —— 一个缓冲区就够。
 */
#ifndef MOSSBOX_WS_CLIENT_H
#define MOSSBOX_WS_CLIENT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include "esp_err.h"

/* 服务端推来的文本消息（cfg 等）回调 */
typedef void (*ws_text_cb_t)(const char *json);

esp_err_t ws_client_init(const char *host, uint16_t port, ws_text_cb_t cb);
bool ws_client_connected(void);
bool ws_client_send_text(const char *s);

/* 取一帧（超时返回 false）。dst 至少 FRAME_MAX_BYTES 字节。 */
bool ws_client_take_frame(uint8_t *dst, size_t cap, size_t *len, uint32_t timeout_ms);

#endif /* MOSSBOX_WS_CLIENT_H */
