/*
 * 显示/灯珠设置（存 NVS，namespace "mossbox"）
 *
 * key 与旧 Arduino 版一致 → 换固件不丢设置。
 */
#ifndef MOSSBOX_SETTINGS_H
#define MOSSBOX_SETTINGS_H

#include <stdint.h>

typedef struct {
    uint8_t rot;          /* 0..3 */
    uint8_t invert;       /* 0/1 */
    uint8_t rgbOrder;     /* 0 = RGB, 1 = BGR */
    uint8_t ledOrder;     /* 0 = RGB, 1 = GRB */
    uint8_t ledBrightness;/* 1..255 */
} dev_settings_t;

void settings_defaults(dev_settings_t *out);
void settings_load(dev_settings_t *out);
void settings_save(const dev_settings_t *s);

#endif /* MOSSBOX_SETTINGS_H */
