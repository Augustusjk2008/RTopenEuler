#!/usr/bin/env python3
"""Control run: qemu-debug-port.py of 20261218-2036 on the 20261218-1928 root file system, whose
debug-port profile is bound to the name eth1 (interface-name=eth1, no [match] path).

prepare() of the test refuses such a profile, so it is shown a profile that passes its check, and the
original 1928 profile is written back into the disposable copy afterwards. Everything else is the
shipped test. Expected: the boot with the debug card named eth1 passes; with it named eth0 the factory
address goes to the other card.

usage (from the repository root): old-profile.py IMAGE - ROOTFS LOG
"""
import importlib.util
import sys
from pathlib import Path

src = Path("openeuler-sbc-sig/scripts/configs/rk1/qemu-debug-port.py").resolve()
spec = importlib.util.spec_from_file_location("qemu_debug_port", src)
test = importlib.util.module_from_spec(spec)
spec.loader.exec_module(test)
read_file, shipped_prepare = test.qemu.read_file, test.prepare


def prepare(rootfs, copy, scratch, password, pubkey, debug_path):
    old = read_file(rootfs, test.PROFILE)
    test.qemu.read_file = lambda img, path: (old.replace(b"interface-name=eth1\n", b"") + f"\n[match]\n{test.BOARD_PATH}\n".encode()
                                             if path == test.PROFILE else read_file(img, path))
    try:
        shipped_prepare(rootfs, copy, scratch, password, pubkey, debug_path)
    finally:
        test.qemu.read_file = read_file
    (scratch / "profile").write_bytes(old)
    p = test.PROFILE
    test.qemu.debugfs(copy, f"rm {p}", f"write {scratch / 'profile'} {p}", f"set_inode_field {p} mode 0100600",
                      f"set_inode_field {p} uid 0", f"set_inode_field {p} gid 0", write=True)


test.prepare = prepare
sys.argv = [str(src)] + sys.argv[1:]
test.main()
