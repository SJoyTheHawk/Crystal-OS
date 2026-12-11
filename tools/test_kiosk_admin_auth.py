#!/usr/bin/env python3
"""Exercise real PBKDF2, cached credentials, single-use tokens and throttling."""
import hashlib
from pathlib import Path
import subprocess
import tempfile
from kiosk_admin_test_support import build_check

CHECK = r'''
int main() {
    assert(sodium_init() >= 0);
    uint8_t salt[16], hash[32]; char hex[65];
    for (unsigned i=0; i<16; ++i) salt[i]=i;
    derive("012345", salt, hash);
    sodium_bin2hex(hex, sizeof(hex), hash, sizeof(hash));
    puts(hex);
    MemoryBackend b; Auth auth(b); char token[kTokenSize], original[kTokenSize];
    assert(auth.initialize(token) && strlen(token)==32 && !auth.provisioned());
    strcpy(original,token);
    assert(auth.authenticate("012345")==Result::NotProvisioned);
    assert(auth.initialize(token) && !*token);
    assert(auth.provision("invalid", "012345", "012345")==Result::InvalidToken);
    for (const char *pin : {"", "12345", "1234567", "abcdef", "12345 "})
        assert(auth.provision(original,pin,pin)==Result::InvalidPin);
    assert(auth.provision(original,"012345","012346")==Result::InvalidPin);
    b.fail_save=true;
    assert(auth.provision(original,"012345","012345")==Result::StorageError);
    assert(!auth.provisioned()); b.fail_save=false;
    assert(auth.provision(original,"012345","012345")==Result::Ok);
    assert(auth.provision(original,"999999","999999")==Result::InvalidToken);
    assert(b.saves==1 && auth.provisioned() && !auth.session_active());
    assert(memcmp(b.saved.hash,"012345",6));
    for(unsigned i=1;i<=4;++i) {
        assert(auth.authenticate("999999")==Result::WrongPin);
        assert(auth.failures()==i && !auth.session_active());
    }
    assert(auth.authenticate("999999")==Result::Locked && auth.lockout_seconds()==60);
    assert(auth.authenticate("012345")==Result::Locked);
    b.now=59999; assert(auth.lockout_seconds()==1);
    assert(auth.change_pin("012345","111111","111111")==Result::Locked);
    b.now=60000; assert(auth.lockout_seconds()==0 && auth.failures()==0);
    assert(auth.authenticate("012345")==Result::Ok && auth.session_active());
    auth.sign_out();
    assert(auth.authenticate("000000")==Result::WrongPin && auth.failures()==1);
    assert(auth.authenticate("012345")==Result::Ok && !auth.failures());
    assert(auth.change_pin("000000","111111","111111")==Result::WrongPin);
    assert(auth.change_pin("012345","111111","111112")==Result::InvalidPin);
    auto old=b.saved; b.fail_save=true;
    assert(auth.change_pin("012345","111111","111111")==Result::StorageError);
    b.fail_save=false;
    assert(auth.authenticate("012345")==Result::Ok);
    assert(auth.change_pin("012345","111111","111111")==Result::Ok);
    assert(!auth.session_active() && memcmp(old.salt,b.saved.salt,16));
    assert(auth.authenticate("012345")==Result::WrongPin);
    assert(auth.authenticate("111111")==Result::Ok);
    assert(auth.issue_reset_token(token)==Result::Ok && !auth.session_active());
    strcpy(original,token);
    assert(auth.issue_reset_token(token)==Result::Ok && strcmp(original,token));
    assert(auth.provision(original,"222222","222222")==Result::InvalidToken);
    assert(auth.provision(token,"222222","222222")==Result::Ok);
    assert(auth.provision(token,"333333","333333")==Result::InvalidToken);
    assert(auth.authenticate("222222")==Result::Ok);
    for(unsigned i=0;i<5;++i) (void)auth.authenticate("000000");
    Auth reboot(b);
    assert(reboot.initialize(token) && !*token && !reboot.session_active() && !reboot.lockout_seconds());
    assert(reboot.authenticate("222222")==Result::Ok);
    MemoryBackend corrupt; corrupt.state=Load::Error; Auth failed(corrupt);
    assert(!failed.initialize(token) && !*token && failed.authenticate("222222")==Result::NotReady);
    assert(failed.issue_reset_token(token)==Result::NotReady);
    corrupt.state=Load::Found; corrupt.saved.version=2;
    assert(!failed.initialize(token));
    puts("PASS: provisioning, verification, exact lockout boundary, change-PIN, reset, reboot and storage failures");
}
'''


def main():
    with tempfile.TemporaryDirectory(prefix='crystal-admin-auth-') as directory:
        exe = build_check(Path(directory), '#include <initializer_list>\n' + CHECK)
        output = subprocess.check_output([str(exe)], text=True)
        expected = hashlib.pbkdf2_hmac('sha256', b'012345', bytes(range(16)), 10000).hex()
        assert output.splitlines()[0] == expected, output
        print('PASS: production PBKDF2 matches Python hashlib (SHA256, 10000 iterations, 16-byte salt)')
        print(output.splitlines()[1])


if __name__ == '__main__':
    main()
