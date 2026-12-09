#!/usr/bin/env python3
"""Exercise the real card reader and CrystalApp lifecycle through LVGL/Brookesia."""
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CHECK = r'''
    ESP_Brookesia_Phone phone(display);
    CardReaderApp app;
    auto *sheet = crystal_stylesheet_create_dark();
    assert(sheet && phone.setTouchDevice(pointer));
    assert(phone.addStylesheet(sheet) && phone.activateStylesheet(sheet));
    delete sheet;
    assert(phone.begin());
    assert(phone.installApp(app) >= 0);
    for (unsigned run = 0; run < 3; ++run) {
        ESP_Brookesia_CoreAppEventData_t event{};
        event.id = app.getId();
        event.type = ESP_BROOKESIA_CORE_APP_EVENT_TYPE_START;
        assert(phone.sendAppEvent(&event)); settle();
        assert(phone.getManager().getActiveApp() == &app);
        assert(app.lifecycle_state() == CrystalApp::LifecycleState::Created);
        assert(phone.sendNavigateEvent(ESP_BROOKESIA_CORE_NAVIGATE_TYPE_BACK)); settle();
        assert(phone.getManager().getActiveApp() == &app);
        event.type = ESP_BROOKESIA_CORE_APP_EVENT_TYPE_STOP;
        assert(phone.sendAppEvent(&event)); settle();
        assert(phone.getManager().getActiveApp() == nullptr);
        assert(app.lifecycle_state() == CrystalApp::LifecycleState::Destroyed);
        assert(app.resources().report().clean());
    }
    assert(phone.uninstallApp(app));
    assert(phone.del());
    puts("PASS: card reader install/start, kiosk Back, stop/restart and clean teardown through Brookesia");
}
'''


def main():
    # Reuse the maintained host renderer's production source/dependency list.
    with tempfile.TemporaryDirectory(prefix='crystal-reader-captures-') as captures:
        subprocess.run([sys.executable, str(ROOT / 'tools/capture_readme.py'),
                        '--output-dir', captures], check=True, stdout=subprocess.DEVNULL)
    work = ROOT / '.cache/card-reader-lifecycle'
    work.mkdir(parents=True, exist_ok=True)
    source = (ROOT / 'sim/screenshots/capture.cpp').read_text()
    source = source[:source.index('    ESP_Brookesia_Phone phone(display);')] + CHECK
    (work / 'check.cpp').write_text('#include "card_reader_app.hpp"\n' + source)
    cmake = (ROOT / '.cache/readme-captures/CMakeLists.txt').read_text()
    cmake = cmake.replace(str(ROOT / 'sim/screenshots/capture.cpp'), str(work / 'check.cpp'))
    cmake += f'''
target_sources(capture PRIVATE "{ROOT}/components/crystal_card_reader/src/card_reader_app.cpp")
target_include_directories(capture PRIVATE "{ROOT}/components/crystal_card_reader/include")
target_compile_definitions(capture PRIVATE CONFIG_CRYSTAL_MODE_KIOSK=1 CONFIG_CRYSTAL_KIOSK_APP=\\"card_reader\\")
target_compile_options(capture PRIVATE -fsanitize=address,undefined -fno-omit-frame-pointer)
target_link_options(capture PRIVATE -fsanitize=address,undefined)
'''
    (work / 'CMakeLists.txt').write_text(cmake)
    subprocess.run(['cmake', '-S', str(work), '-B', str(work / 'build')],
                   check=True, stdout=subprocess.DEVNULL)
    subprocess.run(['cmake', '--build', str(work / 'build'), '-j', '8'],
                   check=True, stdout=subprocess.DEVNULL)
    subprocess.run([str(work / 'build/capture')], check=True, cwd=work)


if __name__ == '__main__':
    main()
