if(CONFIG_CRYSTAL_MODE_KIOSK)
    idf_component_register(
        SRCS "src/crystal_admin.cpp" "src/crystal_admin_esp.cpp"
        INCLUDE_DIRS "include"
        REQUIRES esphome__libsodium
    )
    idf_component_optional_requires(PRIVATE nvs_flash esp_timer driver esp_driver_uart crystal_signature bootloader_support esp_hw_support)
else()
    idf_component_register(SRCS "src/crystal_admin_personal.cpp" INCLUDE_DIRS "include")
endif()
