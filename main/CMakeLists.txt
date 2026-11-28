idf_component_register(
    SRCS "main.c" "sun.c" "settings.c" "settings_store.c" "control_logic.c" "motion_profile.c"
         "debounce.c" "rlog_core.c" "rlog.c" "status_led.c" "led_pattern.c" "qemu_sim.c"
    INCLUDE_DIRS "."
    EMBED_TXTFILES "webpage/index.html" "webpage/style.css" "webpage/script.js"
    PRIV_REQUIRES driver esp_driver_gpio esp_driver_gptimer esp_wifi esp_event esp_netif nvs_flash
                  esp_http_server esp_partition esp_timer esp_eth mdns
)
