idf_component_register(
    SRCS "intercom_app.c" "intercom_core.c" "intercom_runtime.c" "intercom_config.c"
         "intercom_net.c" "intercom_ui.c" "intercom_web.c"
         "../assets/fonts/intercom_native_20.c" "../assets/fonts/intercom_native_30.c" "../assets/fonts/intercom_native_32.c"
    INCLUDE_DIRS "."
    REQUIRES bsp esp_event esp_hw_support esp_netif esp_timer esp_wifi nvs_flash
             esp_http_server app_update json mbedtls
    EMBED_TXTFILES "intercom_web.html"
)
