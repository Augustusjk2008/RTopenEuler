#!/usr/bin/env python3
"""Boot the exact release userspace on emulated virtio media, with temporary writes."""
import argparse
import hashlib
import json
from pathlib import Path
import selectors
import subprocess
import time

p = argparse.ArgumentParser()
for name in ("image", "initrd", "rootfs", "log"):
    p.add_argument(name, type=Path)
args = p.parse_args()
command = [
    "qemu-system-aarch64", "-nodefaults", "-machine", "virt,gic-version=3,virtualization=on",
    "-cpu", "cortex-a72", "-smp", "2", "-m", "1024", "-display", "none", "-monitor", "none",
    "-serial", "stdio", "-nic", "none", "-no-reboot", "-kernel", str(args.image),
    "-initrd", str(args.initrd), "-drive", f"file={args.rootfs},if=none,format=raw,id=root,snapshot=on",
    "-device", "virtio-blk-device,drive=root",
    "-append", "console=ttyAMA0 root=/dev/vda rw rootwait rd.fstab=no fstab=no "
               "systemd.mask=rk1-enroll.service systemd.mask=serial-getty@ttyS0.service "
               "systemd.show_status=yes systemd.unit=multi-user.target panic=-1",
]
with args.log.open("wb") as log, subprocess.Popen(command, stdin=subprocess.DEVNULL,
                                                   stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                                                   bufsize=0) as proc:
    selector = selectors.DefaultSelector()
    selector.register(proc.stdout, selectors.EVENT_READ)
    history = bytearray()
    deadline = time.monotonic() + 180
    try:
        while time.monotonic() < deadline:
            if not selector.select(timeout=1):
                continue
            data = proc.stdout.read(8192)
            if not data:
                break
            log.write(data)
            log.flush()
            history.extend(data)
            if b"rk1 login:" in history or b"Kernel panic" in history:
                break
    finally:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
    assert b"rk1 login:" in history and b"Kernel panic" not in history, "QEMU serial login prompt not reached"
print(json.dumps({"result": "login prompt", "machine": "QEMU virt", "root_device": "/dev/vda",
                  "root_writes": "disposable snapshot", "physical_interfaces_tested": False}))
