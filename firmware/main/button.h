#ifndef MOSSBOX_BUTTON_H
#define MOSSBOX_BUTTON_H

#include <stdint.h>

typedef enum {
    BTN_EV_SINGLE = 0,
    BTN_EV_DOUBLE = 1,
    BTN_EV_LONG   = 2,
    BTN_EV_SETUP  = 3   /* 长按 5s：清凭据重新配网 */
} btn_event_t;

typedef void (*btn_cb_t)(btn_event_t ev);

void btn_init(btn_cb_t cb);
void btn_poll(void);

#endif /* MOSSBOX_BUTTON_H */
