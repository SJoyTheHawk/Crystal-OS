if(NOT IDF_TARGET STREQUAL "esp32p4")
    idf_component_register()
    return()
endif()

idf_component_register(
    SRCS "src/bubstal_proto.cpp"
         "src/bubstal_decoder.cpp"
         "src/bubstal_net.cpp"
         "src/bubstal_icon.c"
         "src/bubstal_ops_app.cpp"
    INCLUDE_DIRS "include"
    REQUIRES crystal_app crystal_http crystal_hal esp_driver_jpeg esp_mm esp_timer
             espressif__esp_new_jpeg espressif__esp_websocket_client lvgl__lvgl mbedtls espressif__cjson
)
target_add_binary_data(${COMPONENT_LIB} "assets/test_frame_720x448.jpg" BINARY RENAME_TO test_frame_720x448_jpg)
target_add_binary_data(${COMPONENT_LIB} "assets/test_patch_128x128.jpg" BINARY RENAME_TO test_patch_128x128_jpg)
target_compile_options(${COMPONENT_LIB} PRIVATE -fexceptions)
