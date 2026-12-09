#!/usr/bin/env python3
"""Check the production kiosk boot-attempt policy and crash/recovery boundaries."""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CHECK = r'''
#include <cassert>
#include <cstdio>
#include "crystal_kiosk_policy.hpp"
int main() {
    const uint8_t image[32]={1}, replacement[32]={2};
    CrystalKioskBootRecord record;
    crystal_kiosk_policy_boot(record,image,false,true,4,0);
    assert(!record.restricted && record.failures==0); // No prior attempt for this image.
    for(unsigned attempt=1;attempt<=3;++attempt) {
        crystal_kiosk_policy_boot(record,image,false,true,4,1000+attempt);
        assert(record.failures==attempt && record.restricted==(attempt==3));
        assert(record.last_reset==4 && record.last_failure_epoch==1000+attempt);
    }
    assert(!crystal_kiosk_policy_healthy(record,60000)); // Held recovery never clears itself.
    crystal_kiosk_policy_boot(record,image,false,false,3,0);
    assert(record.restricted && record.failures==3); // Ordinary warm reboot cannot bypass recovery.
    crystal_kiosk_policy_boot(record,image,false,true,4,0);
    assert(record.restricted && record.failures==3); // Saturating count.
    crystal_kiosk_policy_boot(record,image,true,false,1,0);
    assert(!record.restricted && record.failures==0); // Operator cold restart starts a new budget.
    record.explicit_fault=true;
    crystal_kiosk_policy_boot(record,image,false,false,3,0);
    assert(record.failures==1 && !record.explicit_fault);
    assert(!crystal_kiosk_policy_healthy(record,59999));
    assert(record.failures==1);
    assert(crystal_kiosk_policy_healthy(record,60000));
    assert(record.failures==0);
    // A crash after a full healthy minute starts at one, not the previous budget.
    crystal_kiosk_policy_boot(record,image,false,true,4,2000);
    assert(record.failures==1 && !record.restricted);
    crystal_kiosk_policy_boot(record,image,false,false,3,0);
    assert(record.failures==1); // Nonfault software reset does not consume a retry.
    record.restricted=true;
    crystal_kiosk_policy_boot(record,replacement,false,true,4,0);
    assert(!record.restricted && record.failures==0 && record.image[0]==2);
    record.magic=0; record.restricted=true; record.failures=UINT32_MAX;
    crystal_kiosk_policy_boot(record,image,false,true,4,0);
    assert(!record.restricted && record.failures==0);
    puts("PASS: crash limit, explicit restart, healthy boundary, cold restart, firmware replacement and corrupt record");
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix='crystal-kiosk-policy-') as directory:
        work=Path(directory)
        (work/'check.cpp').write_text(CHECK)
        subprocess.run([os.environ.get('CXX','c++'),'-std=c++17','-Wall','-Wextra','-Werror',
                        '-fsanitize=address,undefined','-I',str(ROOT/'main'),
                        str(work/'check.cpp'),'-o',str(work/'check')],check=True)
        subprocess.run([str(work/'check')],check=True)


if __name__=='__main__':
    main()
