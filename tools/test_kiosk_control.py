#!/usr/bin/env python3
"""Compile production kiosk service/UI entry points and verify they reject access."""
from pathlib import Path
import subprocess
import tempfile
from test_shell_control_launch import function
from kiosk_admin_test_support import build_check

ROOT=Path(__file__).resolve().parents[1]
FIXTURE=r'''
#include <cassert>
#include <cstdio>
static MemoryBackend backend;
static Auth auth(backend);
bool crystal_admin_session_active(){return auth.session_active();}
void vTaskDeleteWithCaps(void*){}
static constexpr int CRYSTAL_CONTROL_ACTION_LAUNCH=0,CRYSTAL_CONTROL_ACTION_UNINSTALL=1,CRYSTAL_CONTROL_ACTION_CLEAR_DATA=2;
struct CrystalAppEntry {};
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
struct CrystalControlAction {int kind=0;const char *id="clock";};
'''
CHECK=r'''
int main() {
    assert(sodium_init()>=0);
    char token[kTokenSize];assert(auth.initialize(token));
    assert(auth.provision(token,"012345","012345")==Result::Ok);
    for (unsigned state=0; state<2; ++state) {
        if(state)assert(auth.authenticate("012345")==Result::Ok);
        assert(crystal_admin_session_active() == (state!=0));
        char pin[7]="123456";
        assert(!crystal_control_enable(pin) && pin[0]=='\0');
        assert(!crystal_control_enable(nullptr));
        assert(!crystal_control_usb_start());
        control_panel_start_worker(nullptr);
        settings_open(); settings_open_at_wifi();settings_push_developer_tools();
        CrystalAppEntry entry;
        assert(!manage_apps_clear_data(&entry) && !manage_apps_clear_data(nullptr));
        for(int kind : {CRYSTAL_CONTROL_ACTION_LAUNCH,CRYSTAL_CONTROL_ACTION_UNINSTALL,CRYSTAL_CONTROL_ACTION_CLEAR_DATA}){
            CrystalControlAction action;action.kind=kind;
            crystal_shell_control_action_event(&action);
        }
        crystal_shell_control_action_event(nullptr);
    }
    puts("PASS: LAN pairing/worker, USB installer, Personal Settings, Developer Tools, launch, uninstall and clear-data stay rejected with real admin session inactive and active");
}
'''


def main():
    control=(ROOT/'components/crystal_control/src/crystal_control.cpp').read_text()
    shell=(ROOT/'components/crystal_shell/src/crystal_shell.cpp').read_text()
    selected='\n'.join(function(control,s) for s in ('bool crystal_control_enable(char pairing_pin[7])','bool crystal_control_usb_start(void)'))
    selected+='\n'+'\n'.join(function(shell,s) for s in ('void settings_open()','void settings_open_at_wifi()','void crystal_shell_control_action_event(const CrystalControlAction *action)', 'static void control_panel_start_worker(void *)', 'void settings_push_developer_tools()', 'bool manage_apps_clear_data(const CrystalAppEntry *entry)'))
    with tempfile.TemporaryDirectory(prefix='crystal-kiosk-control-') as directory:
        work=Path(directory)
        # Build production credential/session state, so future accidental runtime
        # authorization in a service guard is covered with a real active session.
        code='#include <initializer_list>\n#define CONFIG_CRYSTAL_MODE_KIOSK 1\n'+FIXTURE+selected+CHECK
        executable=build_check(work,code)
        subprocess.run([str(executable)],check=True)


if __name__=='__main__': main()
