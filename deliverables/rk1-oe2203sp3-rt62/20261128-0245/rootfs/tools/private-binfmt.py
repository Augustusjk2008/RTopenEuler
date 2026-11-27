#!/usr/bin/env python3
"""Run a command with AArch64 binfmt scoped to a private user and mount namespace."""
import ctypes
import os
import subprocess
import sys

if os.uname().machine == "aarch64":
    os.execvp(sys.argv[1], sys.argv[1:])

libc = ctypes.CDLL(None, use_errno=True)
ready, notify = os.pipe()
resume, mapped = os.pipe()
child = os.fork()
if child == 0:
    os.close(ready)
    os.close(mapped)
    # CLONE_NEWUSER | CLONE_NEWNS, supported by Linux 6.7+ private binfmt.
    if libc.unshare(0x10000000 | 0x00020000) == -1:
        raise OSError(ctypes.get_errno(), "unshare user/mount namespaces")
    os.write(notify, b"1")
    os.close(notify)
    if os.read(resume, 1) != b"1":
        sys.exit(1)
    os.close(resume)
    os.setgid(0)
    os.setuid(0)
    subprocess.run(["mount", "--make-rprivate", "/"], check=True)
    directory = "/tmp/rk1-binfmt"
    os.mkdir(directory)
    subprocess.run(["mount", "-t", "binfmt_misc", "binfmt_misc", directory], check=True)
    if set(os.listdir(directory)) != {"register", "status"}:
        sys.exit("binfmt_misc instance is not empty")
    # 64-bit little endian ELF, AArch64, either executable or PIE.
    magic = bytes.fromhex("7f454c460201010000000000000000000200b700")
    mask = bytes.fromhex("ffffffffffffff00fffffffffffffffffeffffff")
    magic, mask = [b"".join(("\\x%02x" % x).encode() for x in data) for data in (magic, mask)]
    with open(directory + "/register", "wb", buffering=0) as target:
        target.write(b":rk1-aarch64:M::" + magic + b":" + mask + b":/work/qemu-aarch64:POCF")
    # SP3 static-PIE ldconfig intermittently crashes under TCG with randomized
    # emulator placement. Keep this personality local to the build subprocess.
    os.environ["QEMU_RESERVED_VA"] = "0x10000000000"
    os.execvp("setarch", ["setarch", os.uname().machine, "-R", *sys.argv[1:]])

os.close(notify)
os.close(resume)
try:
    if os.read(ready, 1) != b"1":
        sys.exit("could not create private namespace")
    for filename in ["uid_map", "gid_map"]:
        with open("/proc/%d/%s" % (child, filename), "w") as output:
            output.write("0 0 65536\n")
    os.write(mapped, b"1")
finally:
    os.close(mapped)
_, status = os.waitpid(child, 0)
sys.exit(os.waitstatus_to_exitcode(status))
