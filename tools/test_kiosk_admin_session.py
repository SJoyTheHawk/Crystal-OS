#!/usr/bin/env python3
"""Exercise the production RAM-only administrator session clock."""
from pathlib import Path
import subprocess
import tempfile
from kiosk_admin_test_support import build_check
from kiosk_admin_ui_test_support import build_ui

CHECK = r'''
int main() {
    assert(sodium_init() >= 0);
    MemoryBackend backend;
    Auth auth(backend);
    char token[kTokenSize];
    assert(auth.initialize(token));
    assert(auth.provision(token,"123456","123456")==Result::Ok);
    assert(!auth.session_active() && !auth.session_expired());
    assert(auth.authenticate("123456")==Result::Ok);
    assert(auth.session_active() && !auth.session_expired());
    backend.now=179999;
    assert(!auth.session_expired());
    auth.touch(); // Any PRESSED, PRESSING, or CLICKED event has the same refresh.
    backend.now+=179999;
    assert(!auth.session_expired());
    backend.now+=1;
    assert(auth.session_expired()); // Exactly three minutes without a new touch.
    auth.sign_out(); // Explicit sign-out clears both session clocks.
    assert(!auth.session_active() && !auth.session_expired());
    assert(auth.authenticate("123456")==Result::Ok);
    backend.now+=1000;
    auth.touch();
    backend.now+=179999;
    assert(!auth.session_expired());
    auth.sign_out(); // Sign out has the same RAM-only terminal state.
    assert(!auth.session_active());
    Auth after_reboot(backend);
    assert(after_reboot.initialize(token));
    assert(!after_reboot.session_active() && !after_reboot.session_expired());
    assert(after_reboot.authenticate("123456")==Result::Ok);
    assert(auth.authenticate("123456")==Result::Ok);
    for (unsigned minute=0; minute<29; ++minute) { backend.now+=60000; auth.touch(); assert(!auth.session_expired()); }
    backend.now+=59999; auth.touch(); assert(!auth.session_expired());
    backend.now+=1; assert(auth.session_expired()); // Activity cannot extend the absolute 30-minute cap.
    puts("PASS: RAM session refreshes the 3-minute idle timeout and expires at the absolute 30-minute limit");
}
'''


UI_CHECK = r'''
static void unlock(){
    if(!s_quick_root){assert(create_quick_settings());lv_obj_set_y(s_quick_panel,s_quick_y_rest);}
    if(!auth.session_active()){click_text(s_quick_panel,"Admin access");pin("012345");}
    assert(auth.session_active() && !s_admin_settings_open && s_admin_banner);
}
static void locked(){
    assert(!auth.session_active() && !s_admin_settings_open && !s_admin_banner);
    assert(!s_system_page_depth && !s_system_dialog && !s_modal_open);
    if(s_quick_panel)assert(find_label(s_quick_panel,"Admin access"));
}
int main(){
    initialize_display();
    unlock();
    assert(find_label(s_quick_panel,"Sign out"));
    auto *gear=find_label(s_quick_panel,LV_SYMBOL_SETTINGS);assert(gear);
    click_text(s_quick_panel,LV_SYMBOL_SETTINGS);advance(600);
    assert(s_admin_settings_open && s_system_page_depth==1);
    click_text(s_system_page_stack[0],"Display & Power");
    assert(s_system_page_depth==2);
    auto *brightness=find_label(s_system_page_stack[1],"Brightness");assert(brightness);
    auto *row=lv_obj_get_parent(brightness);
    auto *slider=lv_obj_get_child(row,-1);
    for(auto event : {LV_EVENT_PRESSED,LV_EVENT_PRESSING,LV_EVENT_CLICKED}){
        backend.now+=1000;
        lv_event_send(slider,event,nullptr);
        assert(!auth.session_expired());
    }
    auto *dim_row=lv_obj_get_parent(find_label(s_system_page_stack[1],"Dim After"));
    auto *dim=lv_obj_get_child(dim_row,-1);
    lv_dropdown_open(dim);
    auto *list=lv_dropdown_get_list(dim);assert(list);
    backend.now+=179999;
    lv_event_send(list,LV_EVENT_PRESSING,nullptr);
    backend.now+=1;
    assert(!auth.session_expired());
    lv_dropdown_close(dim);
    // Adding a field after page creation must also register its activity.
    auto *late=lv_textarea_create(lv_obj_get_parent(row));
    backend.now+=1000;lv_event_send(late,LV_EVENT_PRESSING,nullptr);
    assert(!auth.session_expired());
    backend.now+=179999;assert(!auth.session_expired());
    backend.now+=1;assert(auth.session_expired());
    keyboard_open=true;const auto hides=keyboard_hides;
    lv_timer_ready(s_admin_timer);lv_timer_handler();
    locked();assert(!keyboard_open && keyboard_hides>hides);
    unlock();close_quick_settings(nullptr);advance(600);
    assert(auth.session_active() && s_admin_banner && !s_admin_settings_open);
    // Reopen the panel; active controls remain available after dismissal.
    assert(create_quick_settings());lv_obj_set_y(s_quick_panel,s_quick_y_rest);
    click_text(s_quick_panel,"Sign out");locked();
    unlock();click_text(s_quick_panel,LV_SYMBOL_SETTINGS);advance(600);
    assert(s_admin_settings_open && s_system_page_depth==1);
    close_settings_and_restore_app();
    assert(auth.session_active() && s_admin_banner && !s_admin_settings_open);
    admin_session_end(false);locked();
    unlock();close_quick_settings(nullptr);advance(600);
    assert(auth.session_active() && s_admin_banner);
    admin_session_end(false);advance(600);
    assert(!s_quick_root && !s_quick_panel && !s_admin_tile);
    unlock();click_text(s_quick_panel,LV_SYMBOL_SETTINGS);advance(600);
    click_text(s_system_page_stack[0],"System");
    click_text(s_system_page_stack[1],"Restart");
    assert(s_system_dialog && s_modal_open);
    backend.now+=180000;lv_timer_ready(s_admin_timer);lv_timer_handler();locked();
    unlock();crystal_shell_admin_sleep();locked();advance(600);
    unlock();crystal_shell_admin_session_end();locked();advance(600);
    assert(!create_quick_settings()); // Failed app cannot expose the public panel.
    puts("PASS: production UI session idle/max expiry, Settings return, panel dismissal, sign-out, restart-dialog expiry, sleep and app failure");
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix='crystal-admin-session-') as directory:
        exe = build_check(Path(directory), CHECK)
        subprocess.run([str(exe)], check=True)
        for executable in build_ui(Path(directory), UI_CHECK):
            subprocess.run([str(executable)], check=True)


if __name__ == '__main__':
    main()
