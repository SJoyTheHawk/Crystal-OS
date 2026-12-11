"""Compile production shell functions, real auth and LVGL with service adapters."""
from pathlib import Path
import subprocess
from kiosk_admin_test_support import ROOT, BACKEND
from test_shell_control_launch import function
from test_p4_visuals import CONF


def build_ui(work, check):
    shell = (ROOT / 'components/crystal_shell/src/crystal_shell.cpp').read_text()
    # Use the actual target-specific layout constants and grid descriptors.
    constants = shell[shell.index('#if CONFIG_IDF_TARGET_ESP32P4\nconstexpr lv_coord_t kHomePillWidth'):shell.index('constexpr size_t kSystemPageDepthMax')]
    grid_start = shell.index('static lv_coord_t s_quick_cols')
    grid_end = shell.index('static lv_coord_t s_quick_rows', grid_start)
    grids = shell[grid_start:shell.index(';', grid_end) + 1]
    signatures = (
        'void wifi_tile_text(char *out, size_t size)',
        'void quick_tile_add_captions(lv_obj_t *tile)',
        'void quick_tile_set_text(lv_obj_t *tile, const char *text)',
        'bool create_quick_settings()',
        'void quick_snapshot_cleanup(lv_timer_t *timer)',
        'void quick_anim_y(void *obj, int32_t y)',
        'void quick_anim_ready(lv_anim_t *anim)',
        'void close_quick_settings(void (*then)())',
        'void update_quick_settings(const ESP_Brookesia_GestureInfo_t &info)',
        'void release_quick_settings(const ESP_Brookesia_GestureInfo_t &info)',
        'void settings_button_feedback(lv_obj_t *button)',
        'lv_obj_t *settings_row(lv_obj_t *parent, const char *label, const char *summary = nullptr)',
        'void settings_row_set_summary(lv_obj_t *row, const char *summary)',
        'void settings_row_reserve_right(lv_obj_t *row, lv_coord_t control_width)',
        'lv_obj_t *settings_switch(lv_obj_t *row, bool checked)',
        'void settings_populate_options(lv_obj_t *content)',
        'void settings_push_display_power()',
        'void settings_push_system()',
        'void close_settings_and_restore_app()',
        'void admin_surface_bubble_tree(lv_obj_t *obj)',
        'void admin_surface_event(lv_event_t *event)',
        'void admin_surface_attach(lv_obj_t *root)',
        'void admin_tile_label(const char *text)',
        'void admin_quick_controls_update(bool active)',
        'void admin_session_end(bool close_settings)',
        'void admin_session_timer(lv_timer_t *timer)',
        'void admin_banner_show()',
        'void admin_pin_close()',
        'void admin_pin_update_status()',
        'void admin_pin_submit()',
        'void admin_pin_key(lv_event_t *event)',
        'void admin_pin_open()',
        'void admin_settings_open()',
        'void system_dialog_close()',
        'void open_restart_confirm()',
        'void crystal_shell_admin_session_end()',
        'void crystal_shell_admin_sleep()',
    )
    declarations = '\n'.join(sig.replace(' = nullptr', '') + ';' for sig in signatures)
    bodies = '\n'.join(function(shell, sig) for sig in signatures)
    gesture = function(shell, 'void on_gesture_pressing(lv_event_t *event)')
    lines = gesture.splitlines()
    start = next(i for i, line in enumerate(lines) if line.strip() == '#if CONFIG_CRYSTAL_MODE_KIOSK')
    depth = 0
    end = start
    for end in range(start, len(lines)):
        directive = lines[end].strip()
        if directive.startswith('#if'):
            depth += 1
        elif directive == '#endif':
            depth -= 1
            if depth == 0:
                break
    gesture = '\n'.join(lines[:end + 1]) + '\n}\n'
    source = BACKEND + '\n#include "kiosk_admin_ui_fixture.hpp"\n' + constants + '\n' + grids + '\n' + declarations + '\n' + bodies + gesture + check
    (work / 'check.cpp').write_text(source)
    (work / 'lv_conf.h').write_text(CONF + '\n#define LV_FONT_MONTSERRAT_24 1\n#define LV_FONT_MONTSERRAT_28 1\n#define LV_USE_SNAPSHOT 1\n')
    (work / 'CMakeLists.txt').write_text(f'''cmake_minimum_required(VERSION 3.16)
project(kiosk_admin_ui LANGUAGES C CXX ASM)
set(CMAKE_CXX_STANDARD 17)
set(LV_CONF_PATH "{work}/lv_conf.h" CACHE STRING "" FORCE)
add_subdirectory("{ROOT}/managed_components/lvgl__lvgl" lvgl)
add_subdirectory("{ROOT}/managed_components/esphome__libsodium" sodium)
foreach(board IN ITEMS 0 1)
  add_executable(check_${{board}} check.cpp "{ROOT}/components/crystal_admin/src/crystal_admin.cpp")
  target_include_directories(check_${{board}} PRIVATE "{ROOT}/tools" "{ROOT}/components/crystal_admin/include")
  target_compile_definitions(check_${{board}} PRIVATE CONFIG_CRYSTAL_MODE_KIOSK=1 CONFIG_IDF_TARGET_ESP32P4=${{board}})
  target_compile_options(check_${{board}} PRIVATE -g -fsanitize=address,undefined)
  target_link_options(check_${{board}} PRIVATE -fsanitize=address,undefined)
  target_link_libraries(check_${{board}} PRIVATE lvgl esphome::sodium)
endforeach()
''')
    subprocess.run(['cmake', '-S', str(work), '-B', str(work / 'build')], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(['cmake', '--build', str(work / 'build'), '-j', '8'], check=True, stdout=subprocess.DEVNULL)
    return [work / f'build/check_{board}' for board in (0, 1)]
