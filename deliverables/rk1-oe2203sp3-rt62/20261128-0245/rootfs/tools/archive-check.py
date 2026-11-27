#!/usr/bin/env python3
import json
import stat
import sys
from pathlib import Path

from rk1_userspace import check_initrd, newc_entries

path = Path(sys.argv[1])
release = sys.argv[2]
report = check_initrd(path, release)
archive = newc_entries(path.read_bytes())
assert archive["/etc/rk1/kernelrelease"][1] == (release + "\n").encode()
assert all("ssh_host_" not in name and "qemu-aarch64" not in name and ".core" != name[-5:] for name in archive)
for file in ("/etc/machine-id", "/etc/cmdline", "/etc/hostname"):
    assert file not in archive or not archive[file][1].strip()
devices = ["/dev/" + n for n in ("console", "null", "kmsg", "random", "urandom")]
assert all(stat.S_ISCHR(archive[node][0]) for node in devices)
report["device_nodes"] = devices
report["kernelrelease"] = release
print(json.dumps(report, indent=2))
