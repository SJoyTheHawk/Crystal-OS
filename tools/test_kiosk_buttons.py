#!/usr/bin/env python3
"""Run the production button task in both profiles with a six-second held input."""
from pathlib import Path
import subprocess
import tempfile
from test_shell_control_launch import function

ROOT=Path(__file__).resolve().parents[1]
FIXTURE=r'''
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <atomic>
#include "crystal_restart_hold.hpp"
using gpio_num_t=int;
static constexpr int kResetButtonGpio=2, kResetPollMs=10, kResetHoldMs=5000;
static constexpr int kP3ButtonGpios[]={2,3};
enum class CrystalButtonId {};
static std::atomic<int32_t> s_restart_hold_remaining{-1};
static std::atomic<uint32_t> s_button_epoch{0};
static unsigned now=0, restarts=0, samples=0;
static bool restart_cancel=false;
static void (*s_button_callback)()=nullptr;
struct Stream { void sample(CrystalButtonId,bool,uint32_t,uint32_t,bool restart) { ++samples; restart_cancel|=restart; } } s_button_stream;
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define pdMS_TO_TICKS(n) (n)
static uint32_t crystal_hal_button_now_ms() { return now; }
static int gpio_get_level(int) { return now<100 ? 1:0; }
static void vTaskDelay(unsigned ms) { now+=ms; if(now>=6500) throw 1; }
static void esp_restart() { ++restarts; throw 1; }
'''
CHECK=r'''
int main() {
    try { reset_button_task(nullptr); } catch(int) {}
#if CONFIG_IDF_TARGET_ESP32P4
    assert(samples>0);
#if CONFIG_CRYSTAL_MODE_KIOSK
    assert(s_restart_hold_remaining.load()==-1 && !restart_cancel);
#else
    assert(s_restart_hold_remaining.load()==0 && restart_cancel);
#endif
    assert(!restarts); // Personal P4 delegates the committed restart to the shell.
#else
    assert(restarts==(CONFIG_CRYSTAL_MODE_KIOSK ? 0u:1u));
#endif
    puts("PASS: held physical input follows Personal/Kiosk restart policy");
}
'''


def main():
    source=(ROOT/'components/crystal_hal/src/crystal_hal.cpp').read_text()
    production=function(source,'void reset_button_task(void *)')
    with tempfile.TemporaryDirectory(prefix='crystal-kiosk-buttons-') as directory:
        work=Path(directory); (work/'check.cpp').write_text(FIXTURE+production+CHECK)
        for p4 in (0,1):
            for kiosk in (0,1):
                executable=work/f'check-{p4}-{kiosk}'
                subprocess.run(['c++','-std=c++17','-fsanitize=address,undefined',
                                f'-DCONFIG_IDF_TARGET_ESP32P4={p4}',f'-DCONFIG_CRYSTAL_MODE_KIOSK={kiosk}',
                                '-I',str(ROOT/'components/crystal_hal/include'),str(work/'check.cpp'),'-o',str(executable)],check=True)
                subprocess.run([str(executable)],check=True)


if __name__=='__main__': main()
