#!/usr/bin/env python3
"""Keep one RK1 VM running for the template tests: vmd.py DIR [SMP]. Writes DIR/vm.json (port), key log-in
with DIR/home/.ssh/id_ed25519; stops when DIR/stop appears."""
import json, os, secrets, subprocess, sys, time
from pathlib import Path
ROOT = Path("$REPO")
sys.path.insert(0, str(ROOT / "tools/rk1-rtbench/tests"))
import qemu_vm
from qemu_vm import RK1VM
if "VMCPU" in os.environ:  # another emulated CPU than the Cortex-A72, e.g. cortex-a76
    start = qemu_vm.subprocess.Popen
    qemu_vm.subprocess.Popen = lambda cmd, *a, **k: start([os.environ["VMCPU"] if x == "cortex-a72" else x for x in cmd], *a, **k)
import paramiko
d = Path(sys.argv[1]).resolve(); d.mkdir(parents=True, exist_ok=True)
smp = int(sys.argv[2]) if len(sys.argv) > 2 else 8
for n in ("stop", "vm.json", "serial.log"): (d / n).unlink(missing_ok=True)
pw = secrets.token_urlsafe(12) + "Aa3!"
b = ROOT / "tmp/rk1-20261225-2000"
vm = RK1VM(b / "kernel-build/out/arch/arm64/boot/Image", "-", b / "rootfs/rootfs.img", pw, smp=smp, mem_mb=3072, log=d / "serial.log")
vm.start()
try:
    home = d / "home"; (home / ".ssh").mkdir(parents=True, exist_ok=True)
    key = home / ".ssh/id_ed25519"
    if not key.exists():
        subprocess.run(["ssh-keygen", "-q", "-t", "ed25519", "-N", "", "-f", str(key)], check=True)
    (d / "askpass.sh").write_text(f"#!/bin/sh\necho '{pw}'\n"); (d / "askpass.sh").chmod(0o700)
    c = paramiko.SSHClient(); c.set_missing_host_key_policy(paramiko.AutoAddPolicy())
    c.connect("127.0.0.1", port=vm.port, username="root", password=pw, timeout=60, allow_agent=False, look_for_keys=False)
    pub = (home / ".ssh/id_ed25519.pub").read_text().strip()
    _, o, _ = c.exec_command(f"umask 077; mkdir -p ~/.ssh /data; echo '{pub}' >> ~/.ssh/authorized_keys; uname -v; nproc")
    print(o.read().decode()); c.close()
    (home / ".ssh/known_hosts").unlink(missing_ok=True)
    (d / "vm.json").write_text(json.dumps({"port": vm.port}))
    while not (d / "stop").exists() and vm.proc.poll() is None:
        vm.pump(0.5)
finally:
    vm.stop()
    (d / "faults.json").write_text(json.dumps(vm.kernel_faults()))
    print("stopped, kernel faults:", vm.kernel_faults())
