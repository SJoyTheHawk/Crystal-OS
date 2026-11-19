#!/usr/bin/env python3
"""Exercise the production bounded AVI reader under ASan/UBSan."""
from pathlib import Path
import os
import subprocess
import tempfile
ROOT = Path(__file__).resolve().parents[1]
HARNESS = r'''
#include "crystal_avi.hpp"
#include <cassert>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
int main(int argc, char **argv) {
    assert(argc == 2);
    std::ifstream file(argv[1], std::ios::binary);
    std::vector<uint8_t> bytes((std::istreambuf_iterator<char>(file)), {});
    std::atomic<bool> cancel{false};
    CrystalAvi avi;
    assert(avi.open(argv[1], cancel));
    assert(avi.width() == 320 && avi.height() == 240);
    assert(avi.frame_count() == 20 && avi.frame_us() == 100000);
    std::vector<uint8_t> buffer(CrystalAvi::kMaxFrame);
    for (unsigned i = 0; i < 20; ++i) {
        assert(avi.read_frame(i, buffer.data(), buffer.size()));
        assert(buffer[0] == 0xff && buffer[1] == 0xd8);
        assert(!avi.read_frame(i, buffer.data(), avi.frame_size(i) - 1));
    }
    assert(!avi.read_frame(20, buffer.data(), buffer.size()));
    assert(avi.open_memory(bytes.data(), bytes.size(), cancel));
    cancel = true; assert(!avi.open_memory(bytes.data(), bytes.size(), cancel)); cancel = false;
    for (size_t n = 0; n < bytes.size(); n += 97) assert(!avi.open_memory(bytes.data(), n, cancel));
    auto bad = bytes; bad[4]=bad[5]=bad[6]=bad[7]=0xff;
    assert(!avi.open_memory(bad.data(), bad.size(), cancel));
    bad = bytes; bad[12]='L'; bad[13]='I'; bad[14]='S'; bad[15]='T';
    bad[16]=bad[17]=bad[18]=bad[19]=0xff;
    assert(!avi.open_memory(bad.data(), bad.size(), cancel));
    bad = bytes;
    for (size_t i = 0; i + 4 < bad.size(); ++i) if (!std::memcmp(bad.data()+i, "MJPG", 4)) std::memcpy(bad.data()+i, "H264", 4);
    assert(!avi.open_memory(bad.data(), bad.size(), cancel));
    // Mutate every byte of the header region: all inputs must terminate safely.
    for (size_t i = 0; i < 4096 && i < bytes.size(); ++i) {
        bad = bytes; bad[i] ^= 0xff;
        (void)avi.open_memory(bad.data(), bad.size(), cancel);
    }
    assert(avi.open_memory(bytes.data(), bytes.size(), cancel));
    avi.close(); assert(avi.frame_count() == 0);
}
'''
def main():
    with tempfile.TemporaryDirectory(prefix='crystal-avi-') as temp:
        work=Path(temp); (work/'check.cpp').write_text(HARNESS)
        subprocess.run(['c++','-std=c++17','-fsanitize=address,undefined','-fno-omit-frame-pointer',
            '-I',str(ROOT/'components/video_app/include'),str(work/'check.cpp'),
            str(ROOT/'components/video_app/src/crystal_avi.cpp'),'-o',str(work/'check')],check=True)
        subprocess.run([str(work/'check'),str(ROOT/'components/video_app/assets/demo.avi')],
            env=dict(os.environ,UBSAN_OPTIONS='halt_on_error=1'),check=True)
    print('AVI parser: valid frames, seeks, cancellation, truncations and malformed chunks passed')
if __name__ == '__main__': main()
