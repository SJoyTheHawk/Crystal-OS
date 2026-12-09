if(IDF_TARGET STREQUAL "esp32p4")
    set(CRYSTAL_P4_BOARD_DIR
        "${PROJECT_DIR}/managed_components/waveshare__waveshare_boards/boards/esp32_p4_wifi6_touch_lcd_4b")
    message(STATUS "Selected Board: esp32_p4_wifi6_touch_lcd_4b")
    message(STATUS "Board Path: ${CRYSTAL_P4_BOARD_DIR}")
    idf_component_register(
        SRC_DIRS "." "${CRYSTAL_P4_BOARD_DIR}"
        INCLUDE_DIRS "." "${CRYSTAL_P4_BOARD_DIR}"
        REQUIRES esp_board_manager
    )
    idf_component_set_property(${COMPONENT_NAME} WHOLE_ARCHIVE TRUE)
else()
    # This P4-only helper component is auto-discovered from components/. Keep
    # it dependency-free on S3, where esp_board_manager is intentionally absent.
    idf_component_register(INCLUDE_DIRS ".")
endif()
