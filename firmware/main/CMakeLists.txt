set(srcs "app_main.c"
    "provision.c"
    "display.c"
    "screen_text.c"
    "ws_client.c"
    "leds.c"
    "button.c"
    "settings.c"
    "tjpgd.c"
    )

idf_component_register(SRCS ${srcs}
                    INCLUDE_DIRS "."
                    REQUIRES esp_websocket_client esp_wifi esp_netif esp_event
                             esp_http_server esp_timer esp_driver_spi esp_driver_gpio
                             esp_driver_rmt esp_driver_ledc esp_system esp_hw_support
                             nvs_flash heap log json esp_lcd
                    PRIV_REQUIRES esp_lcd)

# tjpgd.c / tjpgd.h / tjpgdcnf.h 是 TJpgDec R0.03 上游源码，随本仓库一起分发。
