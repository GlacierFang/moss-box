#include <string.h>

#include "nvs.h"

#include "settings.h"
#include "config.h"

#define NVS_NS "mossbox"

void settings_defaults(dev_settings_t *out)
{
    out->rot = 1;              /* 默认横屏 */
    out->invert = 0;
    out->rgbOrder = 0;
    out->ledOrder = 1;         /* GRB（WS2812B 常见） */
    out->ledBrightness = 200;
}

void settings_load(dev_settings_t *out)
{
    settings_defaults(out);
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READONLY, &h) != ESP_OK) return;
    uint8_t v;
    if (nvs_get_u8(h, "srot", &v) == ESP_OK) out->rot = v;
    if (nvs_get_u8(h, "sinv", &v) == ESP_OK) out->invert = v;
    if (nvs_get_u8(h, "srgb", &v) == ESP_OK) out->rgbOrder = v;
    if (nvs_get_u8(h, "sledord", &v) == ESP_OK) out->ledOrder = v;
    if (nvs_get_u8(h, "sledbrt", &v) == ESP_OK) out->ledBrightness = v;
    nvs_close(h);
    if (out->rot > 3) out->rot = 1;
    if (out->ledBrightness < 1) out->ledBrightness = 1;
}

void settings_save(const dev_settings_t *s)
{
    nvs_handle_t h;
    if (nvs_open(NVS_NS, NVS_READWRITE, &h) != ESP_OK) return;
    nvs_set_u8(h, "srot", s->rot);
    nvs_set_u8(h, "sinv", s->invert);
    nvs_set_u8(h, "srgb", s->rgbOrder);
    nvs_set_u8(h, "sledord", s->ledOrder);
    nvs_set_u8(h, "sledbrt", s->ledBrightness);
    nvs_commit(h);
    nvs_close(h);
}
