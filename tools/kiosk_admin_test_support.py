"""Build the portable production administrator component with bundled libsodium."""
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
BACKEND = r'''
#include "crystal_admin.hpp"
#include "sodium.h"
#include <cassert>
#include <cstdio>
#include <cstring>
using namespace crystal_admin;
struct MemoryBackend : Backend {
    Credential saved{};
    Load state = Load::Missing;
    bool fail_save = false;
    unsigned saves = 0, random_byte = 0;
    uint64_t now = 0;
    Load load(Credential &out) override { out = saved; return state; }
    bool save(const Credential &in) override {
        if (fail_save) return false;
        saved = in; state = Load::Found; ++saves; return true;
    }
    void random(uint8_t *out, size_t n) override { while (n--) *out++ = random_byte++; }
    uint64_t now_ms() const override { return now; }
};
'''


def build_check(work, code):
    (work / 'check.cpp').write_text(BACKEND + code)
    (work / 'CMakeLists.txt').write_text(f'''cmake_minimum_required(VERSION 3.16)
project(kiosk_admin_check LANGUAGES C CXX ASM)
set(CMAKE_CXX_STANDARD 17)
add_subdirectory("{ROOT}/managed_components/esphome__libsodium" sodium)
add_executable(check check.cpp "{ROOT}/components/crystal_admin/src/crystal_admin.cpp")
target_include_directories(check PRIVATE "{ROOT}/components/crystal_admin/include")
target_link_libraries(check PRIVATE esphome::sodium)
target_compile_options(check PRIVATE -g -fsanitize=address,undefined)
target_link_options(check PRIVATE -fsanitize=address,undefined)
''')
    subprocess.run(['cmake', '-S', str(work), '-B', str(work / 'build')], check=True, stdout=subprocess.DEVNULL)
    subprocess.run(['cmake', '--build', str(work / 'build'), '-j', '8'], check=True, stdout=subprocess.DEVNULL)
    return work / 'build/check'
