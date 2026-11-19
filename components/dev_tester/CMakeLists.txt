idf_component_register(
    SRCS "src/dev_tester_app.cpp" "src/dev_tester_icon.c" "src/dev_diagnostics.cpp"
    INCLUDE_DIRS "include"
    REQUIRES lvgl__lvgl crystal_app crystal_shell esp_netif esp_event esp_timer
)
