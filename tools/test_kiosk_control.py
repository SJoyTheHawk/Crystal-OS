#!/usr/bin/env python3
"""Compile production kiosk service/UI entry points and verify they reject access."""
from pathlib import Path
import subprocess
import tempfile
from test_shell_control_launch import function

ROOT=Path(__file__).resolve().parents[1]
FIXTURE=r'''
#include <cassert>
#include <cstdio>
#define ESP_LOGW(...) ((void)0)
#define ESP_LOGD(...) ((void)0)
struct CrystalControlAction {};
'''
CHECK=r'''
int main() {
    char pin[7]="123456";
    assert(!crystal_control_enable(pin) && pin[0]=='\0');
    assert(!crystal_control_enable(nullptr));
    assert(!crystal_control_usb_start());
    settings_open(); settings_open_at_wifi();
    CrystalControlAction action;
    crystal_shell_control_action_event(&action);
    crystal_shell_control_action_event(nullptr);
    puts("PASS: kiosk pairing/LAN enable, USB installer, Settings and management actions are rejected");
}
'''


def main():
    control=(ROOT/'components/crystal_control/src/crystal_control.cpp').read_text()
    shell=(ROOT/'components/crystal_shell/src/crystal_shell.cpp').read_text()
    selected='\n'.join(function(control,s) for s in ('bool crystal_control_enable(char pairing_pin[7])','bool crystal_control_usb_start(void)'))
    selected+='\n'+'\n'.join(function(shell,s) for s in ('void settings_open()','void settings_open_at_wifi()','void crystal_shell_control_action_event(const CrystalControlAction *action)'))
    with tempfile.TemporaryDirectory(prefix='crystal-kiosk-control-') as directory:
        work=Path(directory); (work/'check.cpp').write_text(FIXTURE+selected+CHECK)
        subprocess.run(['c++','-std=c++17','-DCONFIG_CRYSTAL_MODE_KIOSK=1','-fsanitize=address,undefined',str(work/'check.cpp'),'-o',str(work/'check')],check=True)
        subprocess.run([str(work/'check')],check=True)


if __name__=='__main__': main()
