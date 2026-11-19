if(NOT IDF_TARGET STREQUAL "esp32p4")
    idf_component_register()
    return()
endif()
idf_component_register(SRCS "src/video_app.cpp" "src/crystal_avi.cpp" "src/video_icon.c"
    INCLUDE_DIRS "include" REQUIRES crystal_app esp_new_jpeg esp_timer)
target_add_binary_data(${COMPONENT_LIB} "assets/demo.avi" BINARY RENAME_TO crystal_video_demo)
target_compile_options(${COMPONENT_LIB} PRIVATE -fexceptions)
