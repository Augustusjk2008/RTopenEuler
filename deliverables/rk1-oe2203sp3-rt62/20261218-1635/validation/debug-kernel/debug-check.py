#!/usr/bin/env python3
"""Run the release userspace on a debug build of the ktimers kernel (lockdep, atomic-sleep,
preempt and timer-object checks) under timer and mixed load, and collect every report.

The RTBench module is not loaded: the debug options change kernel structures, so a module
built for the release kernel must not be loaded into this one. The timerfd path runs through
the ktimers thread and the rt path through hard hrtimers; the mixed and burst loads add
network, disk, scheduler and memory traffic on every CPU.

usage: debug-check.py IMAGE ROOTFS BUNDLE OUT_DIR
"""
import importlib.util
import json
import os
import re
import secrets
import sys
import tempfile
from pathlib import Path

RK1 = Path("/home/jiangkai/apps/agents/general-guotaihaitong/openeuler-sbc-sig/scripts/configs/rk1")


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, RK1 / file)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


qemu = load("qemu_userspace", "qemu-userspace.py")
fsck = load("qemu_root_fsck", "qemu-root-fsck.py")
ANSI = re.compile(rb"\x1b\[[0-9;]*[mK]")
CASE = re.compile(rb'\{"type":"case_end"[^\r\n]*\}')
REPORTS = re.compile(rb"(possible circular locking|inconsistent lock state|possible recursive locking|"
                     rb"suspicious RCU usage|BUG: [^\r\n]*|WARNING: [^\r\n]*|ODEBUG: [^\r\n]*|"
                     rb"sleeping function called from invalid context|scheduling while atomic|"
                     rb"INFO: possible irq lock inversion|lockdep: [^\r\n]*off)")


def main():
    image, rootfs, bundle, out = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]), Path(sys.argv[4])
    out.mkdir(parents=True, exist_ok=True)
    password = secrets.token_urlsafe(12) + "Aa3!"
    res = {"kernel_image": str(image)}
    with tempfile.TemporaryDirectory(prefix="rk1-dbg-") as tmp, open(out / "serial.log", "wb") as log:
        scratch = Path(tmp)
        disk = scratch / "rootfs.img"
        fsck.prepare(rootfs, disk, scratch, password)
        qemu.debugfs(disk, "mkdir /root/rtb", "mkdir /root/io", f"write {bundle / 'rk1-rtbench'} /root/rtb/rk1-rtbench",
                     "set_inode_field /root/rtb/rk1-rtbench mode 0100755", "set_inode_field /root/rtb/rk1-rtbench uid 0",
                     "set_inode_field /root/rtb/rk1-rtbench gid 0", write=True)
        kernel = qemu.kernel_args(image, "-", "console=ttyAMA0 root=/dev/vda rw rootwait "
                                              "systemd.mask=serial-getty@ttyS2.service systemd.show_status=yes panic=-1")
        command = ["qemu-system-aarch64", "-nodefaults", "-machine", "virt,gic-version=3,virtualization=on",
                   "-cpu", "cortex-a72", "-smp", "4", "-m", "2048", "-display", "none", "-monitor", "none",
                   "-serial", "stdio", "-nic", "none", "-no-reboot", *kernel,
                   "-drive", f"file={disk},if=none,format=raw,id=root", "-device", "virtio-blk-device,drive=root",
                   "-device", "virtio-rng-device"]
        con = fsck.start(command, log, "debug kernel: boot")
        if fsck.login_or_exit(con, 900) != "login":
            raise SystemExit("no login prompt")
        con.send(b"root\r")
        con.expect(rb"Password:", 60)
        con.send(password.encode() + b"\r")
        con.expect(rb"\]# ", 120)
        res["root"] = qemu.root_state(con)
        con.send(b"echo RK1-DBG-$((1+1)) $(grep -c . /proc/lockdep_chains) $(grep -E 'debug_locks:' /proc/lockdep_stats | tr -d ' ') "
                 b"$(ps -eo comm | grep -c '^ktimers/')\r")
        m = con.expect(rb"RK1-DBG-2 (\d+) (\S+) (\d+)\r?\n", 120)
        res["before"] = {"lockdep_chains": int(m[1]), "lockdep": m[2].decode(), "ktimers_threads": int(m[3])}
        con.send(b"/root/rtb/rk1-rtbench run --out /root/run --scenarios idle,mixed,burst --backends timerfd,rt "
                 b"--periods-us 1000 --seconds 60 --warmup-s 2 --io-dir /root/io --soft-priority 0 2>/dev/null "
                 b"| grep -a case_end; echo RK1-RUN-$((1+1)) rc=$((PIPESTATUS[0]+0))\r")
        m = con.expect(rb"RK1-RUN-2 rc=(\d+)\r?\n", 2400)
        res["runner_exit"] = int(m[1])
        res["cases"] = [json.loads(x) for x in CASE.findall(ANSI.sub(b"", bytes(con.seen)))]
        con.send(b"echo RK1-DBG-$((2+1)) $(grep -c . /proc/lockdep_chains) $(grep -E 'debug_locks:' /proc/lockdep_stats | tr -d ' ') "
                 b"$(dmesg | grep -cE 'circular locking|inconsistent lock|recursive locking|BUG:|WARNING:|ODEBUG|invalid context|while atomic')\r")
        m = con.expect(rb"RK1-DBG-3 (\d+) (\S+) (\d+)\r?\n", 120)
        res["after"] = {"lockdep_chains": int(m[1]), "lockdep": m[2].decode(), "dmesg_reports": int(m[3])}
        con.send(b"dmesg > /root/dmesg.txt; systemctl poweroff\r")
        con.close(300)
    serial = ANSI.sub(b"", (out / "serial.log").read_bytes())
    res["serial_reports"] = sorted(set(x.decode(errors="replace") for x in REPORTS.findall(serial)))
    ok = (res["before"]["lockdep"] == "debug_locks:1" and res["after"]["lockdep"] == "debug_locks:1"
          and res["after"]["dmesg_reports"] == 0 and not res["serial_reports"] and res["runner_exit"] == 0
          and len(res["cases"]) == 6 and qemu.root_ok(res["root"])
          and res["before"]["ktimers_threads"] == int(os.environ.get("EXPECT_KTIMERS", "4")))
    res["result"] = "pass" if ok else "fail"
    (out / "result.json").write_text(json.dumps(res, indent=1) + "\n")
    print(json.dumps({k: v for k, v in res.items() if k != "cases"}, indent=1))
    for c in res["cases"]:
        for g, s in c["groups"].items():
            print(c["file"], g, "p99.9", s["nd_p999_us"], "max", s["max_nodeep_us"], "skipped", s["skipped"])
    sys.exit(0 if ok else 1)


if __name__ == "__main__":
    main()
