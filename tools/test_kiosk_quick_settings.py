#!/usr/bin/env python3
"""Exercise the production kiosk panel, PIN overlay and shared Settings in LVGL."""
import argparse
from pathlib import Path
import subprocess
import tempfile
from kiosk_admin_ui_test_support import build_ui
from test_manage_apps_page import png_from_ppm

CHECK = r'''
void assert_settings_blocks_quick_settings(){
    assert(s_system_page_depth && !s_quick_root);
    auto *target=lv_obj_create(lv_layer_top());
    lv_obj_add_event_cb(target,on_gesture_pressing,LV_EVENT_VALUE_CHANGED,nullptr);
    ESP_Brookesia_GestureInfo_t pull;
    pull.start_x=lv_disp_get_hor_res(nullptr)-10;pull.stop_y=kQuickPanelHeight;
    pull.direction=ESP_BROOKESIA_GESTURE_DIR_DOWN;
    // Include an already-owned swipe, as well as a fresh gesture.
    for(auto owner : {CrystalGestureOwner::None,CrystalGestureOwner::QuickSettings}){
        s_gesture_owner=owner;
        lv_event_send(target,LV_EVENT_VALUE_CHANGED,&pull);
        assert(s_gesture_owner==CrystalGestureOwner::App);
        assert(!create_quick_settings());
        release_quick_settings(pull);advance(600);
        assert(!s_quick_root && !s_quick_settings_open);
    }
    s_gesture_owner=CrystalGestureOwner::None;
    lv_obj_del(target);
    assert(auth.session_active() && s_admin_banner);
}
int main(int argc,char **argv){
    initialize_display();
    auto *gestures=lv_obj_create(lv_layer_top());
    lv_obj_add_event_cb(gestures,on_gesture_pressing,LV_EVENT_VALUE_CHANGED,nullptr);
    ESP_Brookesia_GestureInfo_t pull;
    pull.start_x=lv_disp_get_hor_res(nullptr)-10;pull.stop_y=kQuickPanelHeight;
    pull.direction=ESP_BROOKESIA_GESTURE_DIR_DOWN;
    lv_event_send(gestures,LV_EVENT_VALUE_CHANGED,&pull);
    assert(s_quick_root && s_gesture_owner==CrystalGestureOwner::QuickSettings);
    release_quick_settings(pull);advance(600);
    assert(s_quick_settings_open && s_quick_catcher);
    assert(lv_obj_get_y(s_quick_panel)==s_quick_y_rest);
    s_gesture_owner=CrystalGestureOwner::None;
    lv_obj_del(gestures);
    assert(type_count(s_quick_panel,&lv_bar_class)==2);
    assert(type_count(s_quick_panel,&lv_btn_class)==5);
    assert(find_label(s_quick_panel,"Admin access"));
    assert(s_admin_energy_tile && s_admin_auto_dim_tile);
    for(auto *tile : {s_admin_wifi_tile,s_admin_energy_tile,s_admin_settings_tile,s_admin_auto_dim_tile})
        assert(lv_obj_has_flag(tile,LV_OBJ_FLAG_HIDDEN) && !lv_obj_has_state(tile,LV_STATE_DISABLED));
    assert(!find_label(s_quick_panel,"Manage Apps"));
    lv_obj_update_layout(s_quick_panel);
    lv_area_t area{};lv_obj_get_coords(s_quick_panel,&area);
    assert(area.x1>=0 && area.x2<lv_disp_get_hor_res(nullptr));
    assert(area.y1>=0 && area.y2<lv_disp_get_ver_res(nullptr));
    if(argc>1)snapshot((std::string(argv[1])+"-quick.ppm").c_str());
    click_text(s_quick_panel,"Admin access");
    assert(!strcmp(lv_label_get_text(s_admin_pin_status),""));
    assert(s_admin_pin_overlay && s_modal_open);
    assert(find_label(s_admin_pin_overlay,"Enter administrator PIN"));
    click_text(s_admin_pin_overlay,"0");click_text(s_admin_pin_overlay,"1");
    assert(s_admin_pin_length==2 && !strcmp(s_admin_pin_digits,"01"));
    assert(lv_obj_get_child_cnt(s_admin_pin_dots)==6);
    for(unsigned i=0;i<6;++i){
        auto *dot=lv_obj_get_child(s_admin_pin_dots,i);
        assert(lv_obj_get_style_bg_opa(dot,0)==(i<2?LV_OPA_COVER:LV_OPA_TRANSP));
        assert(lv_obj_get_style_width(dot,0)>=20);
    }
    if(argc>1)snapshot((std::string(argv[1])+"-pin-entered.ppm").c_str());
    auto *card=lv_obj_get_child(s_admin_pin_overlay,0);
    lv_obj_add_flag(card,LV_OBJ_FLAG_EVENT_BUBBLE);
    lv_event_send(card,LV_EVENT_CLICKED,nullptr);
    assert(s_admin_pin_overlay && s_admin_pin_length==2);
    click_text(s_admin_pin_overlay,LV_SYMBOL_BACKSPACE);assert(s_admin_pin_length==1);
    click_text(s_admin_pin_overlay,LV_SYMBOL_BACKSPACE);assert(s_admin_pin_length==0);
    if(argc>1)snapshot((std::string(argv[1])+"-pin.ppm").c_str());
    click_text(s_admin_pin_overlay,"7");
    lv_event_send(s_admin_pin_overlay,LV_EVENT_CLICKED,nullptr);
    assert(!s_admin_pin_overlay && !s_modal_open && !s_admin_lockout_timer);
    assert(!s_admin_pin_length && !s_admin_pin_digits[0] && !auth.session_active());
    assert(s_quick_settings_open);
    click_text(s_quick_panel,"Admin access");
    assert(s_admin_pin_overlay && !s_admin_pin_length);
    click_text(s_admin_pin_overlay,LV_SYMBOL_CLOSE);
    assert(!s_admin_pin_overlay && !s_modal_open);
    click_text(s_quick_panel,"Admin access");
    for(unsigned attempt=1;attempt<=5;++attempt){
        pin("999999");assert(!auth.session_active());assert(!s_admin_pin_length);
        if(attempt==1)assert(!strcmp(lv_label_get_text(s_admin_pin_status),"4 attempts remaining"));
    }
    assert(auth.lockout_seconds()==60);
    assert(strstr(lv_label_get_text(s_admin_pin_status),"60 seconds"));
    click_text(s_admin_pin_overlay,"0");assert(!s_admin_pin_length);
    lv_event_send(s_admin_pin_overlay,LV_EVENT_CLICKED,nullptr);
    click_text(s_quick_panel,"Admin access");
    assert(auth.lockout_seconds()==60);
    advance(60000);assert(!auth.lockout_seconds());
    pin("012345");assert(auth.session_active() && !s_admin_settings_open);
    assert(!s_admin_pin_overlay && !s_modal_open && s_admin_banner);
    assert(find_label(s_quick_panel,"Sign out") && !find_label(s_quick_panel,"Admin mode"));
    assert(!lv_obj_has_flag(s_admin_wifi_tile,LV_OBJ_FLAG_HIDDEN));
    assert(lv_obj_get_width(s_quick_panel)==kQuickPanelWidth);
    lv_obj_update_layout(s_quick_panel);
    if(argc>1)snapshot((std::string(argv[1])+"-admin.ppm").c_str());
    assert(find_label(s_admin_banner,"Admin mode — active"));
    assert(s_system_page_depth==0);
    click_text(s_quick_panel,LV_SYMBOL_SETTINGS);advance(600);
    assert(s_admin_settings_open && s_system_page_depth==1);
    auto *page=s_system_page_stack[0];
    for(const char *label : {"Settings","Network","Display & Power","Sound","Region & Time","System"})
        assert(find_label(page,label));
    for(const char *label : {"Manage Apps","Developer Tools","Administrator settings","Network diagnostics","Sleep timeout","Soft restart"})
        assert(!find_label(page,label));
    assert_settings_blocks_quick_settings();
    if(argc>1)snapshot((std::string(argv[1])+"-settings.ppm").c_str());
    click_text(page,"Display & Power");
    assert(s_system_page_depth==2);
    auto *power=s_system_page_stack[1];
    assert_settings_blocks_quick_settings();
    auto *dim=lv_obj_get_child(lv_obj_get_parent(find_label(power,"Dim After")),-1);
    lv_dropdown_open(dim);
    assert_settings_blocks_quick_settings();
    lv_dropdown_close(dim);
    s_keyboard_open=true;
    assert_settings_blocks_quick_settings();
    s_keyboard_open=false;
    for(const char *label : {"Brightness","Auto Dimming","Dim After","Screen Off After","Dim Brightness","Energy Saving","Battery"})
        assert(find_label(power,label));
    auto *brightness_row=lv_obj_get_parent(find_label(power,"Brightness"));
    auto *brightness=lv_obj_get_child(brightness_row,-1);
    lv_slider_set_value(brightness,42,LV_ANIM_OFF);
    lv_event_send(brightness,LV_EVENT_VALUE_CHANGED,nullptr);
    assert(brightness_level==42);
    if(argc>1)snapshot((std::string(argv[1])+"-display-power.ppm").c_str());
    system_page_pop();
    click_text(page,"System");
    assert(s_system_page_depth==2);
    for(const char *label : {"Check for Updates","About","Device Status","Restart"})
        assert(find_label(s_system_page_stack[1],label));
    click_text(s_system_page_stack[1],"Restart");
    assert(s_system_dialog && s_modal_open);
    assert_settings_blocks_quick_settings();
    system_dialog_close();
    system_page_pop();
    close_settings_and_restore_app();
    assert(auth.session_active() && s_admin_banner && !s_system_page_depth);
    assert(!s_quick_root);
    gestures=lv_obj_create(lv_layer_top());
    lv_obj_add_event_cb(gestures,on_gesture_pressing,LV_EVENT_VALUE_CHANGED,nullptr);
    lv_event_send(gestures,LV_EVENT_VALUE_CHANGED,&pull);
    assert(s_quick_root && s_gesture_owner==CrystalGestureOwner::QuickSettings);
    release_quick_settings(pull);advance(600);
    lv_obj_del(gestures);
    assert(s_quick_settings_open);
    click_text(s_quick_panel,"Sign out");
    assert(!auth.session_active() && !s_admin_banner && find_label(s_quick_panel,"Admin access"));
    assert(lv_obj_get_width(s_quick_panel)==kQuickPanelCompactWidth);
    puts("PASS: real LVGL kiosk panel, delayed failure count, masked PIN/backspace, admin tiles, Settings return and explicit sign-out");
}
'''


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--output-dir', type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix='crystal-kiosk-ui-') as directory:
        work = Path(directory)
        for board, exe in zip(('s3', 'p4'), build_ui(work, CHECK)):
            command = [str(exe)]
            if args.output_dir:
                args.output_dir.mkdir(parents=True, exist_ok=True)
                command.append(str(args.output_dir.resolve()/board))
            subprocess.run(command, check=True)
        if args.output_dir:
            for path in args.output_dir.glob('*.ppm'):
                png_from_ppm(path)


if __name__ == '__main__':
    main()
