#!/usr/bin/env python3
"""run.py: boot a batch's root file system in QEMU, copy folders into it, run one command as root, keep output and kernel log.

run.py OUT.txt BATCH [--image Image] [--modules DIR] [--smp N] [--mem MB] [--append "..."] [--dir DIR]... [--timeout S] COMMAND
Every --dir DIR appears as /data/t/<name of DIR>. --modules replaces /lib/modules (for a kernel other than the batch's own).
"""
import argparse, io, os, secrets, subprocess, sys, tarfile, threading, time
from pathlib import Path
ROOT = Path("$REPO"); sys.path.insert(0, str(ROOT / "tools/rk1-rtbench/tests"))
import paramiko
from qemu_vm import RK1VM

a = argparse.ArgumentParser()
a.add_argument("out"); a.add_argument("batch"); a.add_argument("command")
a.add_argument("--image"); a.add_argument("--modules"); a.add_argument("--smp", type=int, default=4); a.add_argument("--mem", type=int, default=2048)
a.add_argument("--append", default=""); a.add_argument("--dir", action="append", default=[]); a.add_argument("--timeout", type=int, default=300); a.add_argument("--poweroff", action="store_true", help="shut the system down in the end and wait for it")
o = a.parse_args(); out = Path(o.out); b = ROOT / f"tmp/rk1-{o.batch}"; pw = secrets.token_urlsafe(12) + "Aa3!"
vm = RK1VM(o.image or b / "kernel-build/out/arch/arm64/boot/Image", "-", b / "rootfs/rootfs.img", pw, smp=o.smp, mem_mb=o.mem,
           log=out.with_suffix(".serial"), append=o.append)
t0 = time.time(); vm.start(timeout=int(os.environ.get("RK1_BOOT_TIMEOUT", "420"))); rc = 99; t1 = time.time()
# The serial port is a pipe: unless somebody reads it all the time, a long kernel message blocks the whole VM.
running = True
def drain():
    while running: vm.pump(0.2)
reader = threading.Thread(target=drain, daemon=True); reader.start()
try:
    c = paramiko.SSHClient(); c.set_missing_host_key_policy(paramiko.AutoAddPolicy())
    c.connect("127.0.0.1", port=vm.port, username="root", password=pw, timeout=60, allow_agent=False, look_for_keys=False)
    c.get_transport().set_keepalive(10)
    def feed(cmd, data):
        i, so, se = c.exec_command(cmd, timeout=300); i.write(data); i.channel.shutdown_write(); r = so.channel.recv_exit_status()
        if r: raise SystemExit(f"{cmd}: {se.read().decode()}")
    buf = io.BytesIO()
    with tarfile.open(fileobj=buf, mode="w:gz", compresslevel=3, format=tarfile.GNU_FORMAT) as t:
        for d in o.dir: t.add(d, Path(d).resolve().name, filter=lambda i: (setattr(i, "uid", 0), setattr(i, "gid", 0), i)[-1])
        if o.modules: t.add(o.modules, "lib-modules")
    feed("mkdir -p /data/t && tar -xzf - -C /data/t", buf.getvalue())
    if o.modules: feed("mount --bind /data/t/lib-modules/lib/modules /lib/modules", b"")
    print(f"booted and filled after {time.time() - t0:.0f} s", flush=True); t1 = time.time()
    ch = c.get_transport().open_session(); ch.set_combine_stderr(True); ch.exec_command(f"cd /data/t && timeout {o.timeout} bash -c '{o.command}'")
    with out.open("wb") as f:
        while True:
            d = ch.recv(65536)
            if not d: break
            f.write(d); f.flush()
    rc = ch.recv_exit_status()
    _, so, _ = c.exec_command("dmesg", timeout=60); out.with_suffix(".dmesg").write_bytes(so.read())
    if o.poweroff:
        c.exec_command("systemctl poweroff"); t2 = time.time()
        while vm.proc.poll() is None and time.time() - t2 < 240: time.sleep(0.5)
        off = "shut down after %.0f s" % (time.time() - t2) if vm.proc.poll() is not None else "DID NOT SHUT DOWN"; print(off); rc = rc or (off[0] == "D")
    c.close()
finally:
    running = False; reader.join(5); vm.stop()
faults = vm.kernel_faults()
print(f"{out.name}: exit {rc}, {time.time() - t1:.0f} s; kernel faults: {faults or 'none'}")
sys.exit(1 if rc or faults else 0)
