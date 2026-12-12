set(CRYSTAL_BOARD_COMPONENT esp32_s3_touch_lcd_4b)
option(CRYSTAL_WIFI_DIAGNOSTICS "Enable optional UART WiFi diagnostic commands" OFF)
set(CRYSTAL_LVGL_PORT_COMPONENT esp_lvgl_port)
if(IDF_TARGET STREQUAL "esp32p4")
    set(CRYSTAL_BOARD_COMPONENT crystal_board_p4)
    set(CRYSTAL_LVGL_PORT_COMPONENT)
endif()

if(CONFIG_CRYSTAL_MODE_KIOSK)
    if(CRYSTAL_PHASE14_DEVICE_TEST)
        message(FATAL_ERROR "The Phase 14 developer test cannot be enabled in the Kiosk profile")
    endif()
    if(CONFIG_CRYSTAL_KIOSK_APP STREQUAL "clock")
        set(CRYSTAL_SELECTED_APP_COMPONENT clock_app)
        set(CRYSTAL_SELECTED_APP_DEFINE CRYSTAL_KIOSK_APP_CLOCK=1)
    elseif(CONFIG_CRYSTAL_KIOSK_APP STREQUAL "weather")
        set(CRYSTAL_SELECTED_APP_COMPONENT weather_app)
        set(CRYSTAL_SELECTED_APP_DEFINE CRYSTAL_KIOSK_APP_WEATHER=1)
    elseif(CONFIG_CRYSTAL_KIOSK_APP STREQUAL "calculator")
        set(CRYSTAL_SELECTED_APP_COMPONENT calculator_app)
        set(CRYSTAL_SELECTED_APP_DEFINE CRYSTAL_KIOSK_APP_CALCULATOR=1)
    elseif(CONFIG_CRYSTAL_KIOSK_APP STREQUAL "card_reader")
        set(CRYSTAL_SELECTED_APP_COMPONENT crystal_card_reader)
        set(CRYSTAL_SELECTED_APP_DEFINE CRYSTAL_KIOSK_APP_CARD_READER=1)
    elseif(CONFIG_CRYSTAL_KIOSK_APP STREQUAL "video" AND IDF_TARGET STREQUAL "esp32p4")
        set(CRYSTAL_SELECTED_APP_COMPONENT video_app)
        set(CRYSTAL_SELECTED_APP_DEFINE CRYSTAL_KIOSK_APP_VIDEO=1)
    elseif(CONFIG_CRYSTAL_KIOSK_APP STREQUAL "bubstal_ops" AND IDF_TARGET STREQUAL "esp32p4")
        set(CRYSTAL_SELECTED_APP_COMPONENT bubstal_ops_app)
        set(CRYSTAL_SELECTED_APP_DEFINE CRYSTAL_KIOSK_APP_BUBSTAL_OPS=1)
    else()
        set(CRYSTAL_KIOSK_APP_IDS clock weather calculator card_reader)
        if(IDF_TARGET STREQUAL "esp32p4")
            list(APPEND CRYSTAL_KIOSK_APP_IDS video bubstal_ops)
        endif()
        message(FATAL_ERROR
            "Unsupported CRYSTAL_KIOSK_APP='${CONFIG_CRYSTAL_KIOSK_APP}' for ${IDF_TARGET}. "
            "Allowed IDs: ${CRYSTAL_KIOSK_APP_IDS}")
    endif()
    set(CRYSTAL_APP_COMPONENTS ${CRYSTAL_SELECTED_APP_COMPONENT})
    message(WARNING
        "Kiosk profile is experimental: '${CONFIG_CRYSTAL_KIOSK_APP}' is fixed at build time and "
        "basic shell/control guards are enabled, but kiosk behavior and recovery are not fully "
        "qualified. Do not deploy it.")
else()
    set(CRYSTAL_APP_COMPONENTS dev_tester clock_app weather_app calculator_app)
    set(CRYSTAL_PERSONAL_RUNTIME_COMPONENTS crystal_declarative crystal_script)
    if(IDF_TARGET STREQUAL "esp32p4")
        list(APPEND CRYSTAL_APP_COMPONENTS video_app bubstal_ops_app)
    endif()
endif()

idf_component_register(
    SRCS "main.cpp" "crystal_memory.c" "crystal_version.c" "crystal_crash.c" "crystal_update.c" "crystal_update_manifest.c"
    INCLUDE_DIRS "."
    REQUIRES ${CRYSTAL_APP_COMPONENTS} ${CRYSTAL_PERSONAL_RUNTIME_COMPONENTS} crystal_hal crystal_core crystal_app crystal_registry crystal_package crystal_signature crystal_control crystal_admin crystal_shell esp-brookesia ${CRYSTAL_LVGL_PORT_COMPONENT} ${CRYSTAL_BOARD_COMPONENT} crystal_wifi_diagnostics nvs_flash esp_timer espcoredump esp_https_ota app_update mbedtls
)

# Deployment Kconfig is unavailable during IDF's early dependency scan. Add
# the selected app's include/link requirements once that configuration exists.
idf_component_optional_requires(PRIVATE ${CRYSTAL_APP_COMPONENTS})

if(CONFIG_CRYSTAL_MODE_KIOSK)
    target_sources(${COMPONENT_LIB} PRIVATE "crystal_kiosk_recovery.cpp")
endif()

set(CRYSTAL_KIOSK_FAILURE_TEST "none" CACHE STRING "Development kiosk fault fixture: none, missing, start, stop, panic")
if(NOT CRYSTAL_KIOSK_FAILURE_TEST STREQUAL "none")
    if(NOT CONFIG_CRYSTAL_MODE_KIOSK OR NOT CRYSTAL_KIOSK_FAILURE_TEST MATCHES "^(missing|start|stop|panic)$")
        message(FATAL_ERROR "Kiosk fault fixtures require Kiosk mode and missing, start, stop, or panic")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CRYSTAL_KIOSK_FAILURE_TEST="${CRYSTAL_KIOSK_FAILURE_TEST}")
endif()

target_compile_options(${COMPONENT_LIB} PUBLIC -Wno-missing-field-initializers)
if(CRYSTAL_SELECTED_APP_DEFINE)
    target_compile_definitions(${COMPONENT_LIB} PRIVATE ${CRYSTAL_SELECTED_APP_DEFINE})
endif()

if(CRYSTAL_WIFI_DIAGNOSTICS)
    if(NOT IDF_TARGET STREQUAL "esp32p4")
        message(FATAL_ERROR "UART WiFi checks currently target the P4 UART0 console")
    endif()
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CRYSTAL_WIFI_DIAGNOSTICS=1)
endif()

# Brookesia's allocator does not cover LVGL's own widgets/styles. Wire LVGL's
# allocator itself so package UI construction cannot consume internal RAM.
idf_component_get_property(crystal_lvgl_lib lvgl__lvgl COMPONENT_LIB)
target_include_directories(${crystal_lvgl_lib} PRIVATE "${CMAKE_CURRENT_LIST_DIR}")
target_compile_definitions(${crystal_lvgl_lib} PRIVATE
    LV_MEM_CUSTOM_INCLUDE="crystal_memory.h"
    LV_MEM_CUSTOM_ALLOC=crystal_ui_malloc
    LV_MEM_CUSTOM_REALLOC=crystal_ui_realloc
    LV_MEM_CUSTOM_FREE=crystal_ui_free)

option(CRYSTAL_PHASE14_DEVICE_TEST "Run the Calculator package test on the device (one automatic reboot)" OFF)
set(CRYSTAL_PHASE14_DEVICE_TEST_RUN "1" CACHE STRING "Increase to repeat a completed Phase 14 device test")
if(CRYSTAL_PHASE14_DEVICE_TEST)
    string(LENGTH "${CRYSTAL_PHASE14_DEVICE_TEST_RUN}" phase14_run_length)
    if(NOT CRYSTAL_PHASE14_DEVICE_TEST_RUN MATCHES "^[1-9][0-9]*$" OR phase14_run_length GREATER 9)
        message(FATAL_ERROR "CRYSTAL_PHASE14_DEVICE_TEST_RUN must be a positive integer with at most 9 digits")
    endif()
    idf_build_get_property(phase14_python PYTHON)
    set(phase14_fixture "${CMAKE_CURRENT_BINARY_DIR}/phase14_calculator.capp")
    add_custom_command(OUTPUT "${phase14_fixture}"
        COMMAND "${phase14_python}" "${PROJECT_DIR}/tools/prepare_phase14_device_test.py" "${phase14_fixture}"
        DEPENDS "${PROJECT_DIR}/tools/prepare_phase14_device_test.py"
                "${PROJECT_DIR}/tools/crystal.py"
                "${PROJECT_DIR}/examples/calculator_package/app.yaml"
                "${PROJECT_DIR}/examples/calculator_package/calculator.native"
        VERBATIM)
    target_add_binary_data(${COMPONENT_LIB} "${phase14_fixture}" BINARY RENAME_TO phase14_calculator_capp)
    target_sources(${COMPONENT_LIB} PRIVATE "crystal_phase14_device_test.cpp")
    target_compile_definitions(${COMPONENT_LIB} PRIVATE CRYSTAL_PHASE14_DEVICE_TEST=1
        CRYSTAL_PHASE14_DEVICE_TEST_RUN=${CRYSTAL_PHASE14_DEVICE_TEST_RUN})
endif()

# Brookesia creates most UI objects. Route those allocations to octal PSRAM.
if(CONFIG_ESP_BROOKESIA_MEMORY_USE_CUSTOM)
    idf_build_get_property(build_components BUILD_COMPONENTS)
    foreach(component ${build_components})
        if(component MATCHES "esp-brookesia" OR component MATCHES "espressif__esp-brookesia")
            set(brookesia_component ${component})
            break()
        endif()
    endforeach()

    if(NOT DEFINED brookesia_component)
        message(FATAL_ERROR "Component 'esp-brookesia' not found")
    endif()

    idf_component_get_property(brookesia_lib ${brookesia_component} COMPONENT_LIB)
    target_compile_options(
        ${brookesia_lib}
        PUBLIC
            "-DESP_BROOKESIA_MEMORY_CUSTOM_MALLOC(x)=heap_caps_aligned_alloc(1, x, MALLOC_CAP_SPIRAM)"
            "-DESP_BROOKESIA_MEMORY_CUSTOM_FREE=free"
    )
endif()

set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fexceptions")

set(CRYSTAL_STORAGE_IMAGE_SIZE 0x200000)
if(IDF_TARGET STREQUAL "esp32p4")
    set(CRYSTAL_STORAGE_IMAGE_SIZE 0x400000)
endif()

spiffs_create_partition_image(
    storage
    ../assets
    FLASH_IN_PROJECT
    SPIFFS_IMAGE_FLAGS="-b 4096 -p 256 -s ${CRYSTAL_STORAGE_IMAGE_SIZE} -q"
)

# A factory image is generated explicitly; normal boots never reformat apps.
littlefs_create_partition_image(apps ../apps_factory FLASH_IN_PROJECT)
