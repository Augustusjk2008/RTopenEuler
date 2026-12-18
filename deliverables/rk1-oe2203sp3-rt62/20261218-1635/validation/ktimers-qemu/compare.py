#!/usr/bin/env python3
"""Soft timer path with and without the ktimers patch (0010), measured by RTBench in QEMU.

Each kernel boots the same root file system copy (QEMU virt, 4 Cortex-A72 vCPUs, no
initrd). RTBench's board runner measures the soft hrtimer, timerfd and clock_nanosleep
paths at a 1 ms period, idle and under the mixed load, twice: with the timer softirq
thread at its default priority (--soft-priority 0) and raised to SCHED_FIFO 80.

usage: compare.py OUT_DIR ROOTFS BUNDLE LABEL=IMAGE [LABEL=IMAGE ...]
"""
import importlib.util
import json
import re
import secrets
import sys
import tempfile
import threading
from pathlib import Path

RK1 = Path("/home/jiangkai/apps/agents/general-guotaihaitong/openeuler-sbc-sig/scripts/configs/rk1")


def load(name, file):
    spec = importlib.util.spec_from_file_location(name, RK1 / file)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


qemu = load("qemu_userspace", "qemu-userspace.py")
fsck = load("qemu_root_fsck", "qemu-root-fsck.py")
CASE = re.compile(rb'\{"type":"case_end"[^\r\n]*\}')
ANSI = re.compile(rb"\x1b\[[0-9;]*[mK]")      # the image's grep alias colours its matches
DONE = re.compile(rb"RK1-CMP-(\d+) rc=(\d+)\r?\n")
PLAN = "--scenarios idle,mixed --backends soft,timerfd,rt --periods-us 1000 --seconds 20 --warmup-s 2 --io-dir /root/io"


def one(label, image, rootfs, bundle, out):
    password = secrets.token_urlsafe(12) + "Aa3!"
    result = {"kernel_image": str(image), "runs": {}}
    with tempfile.TemporaryDirectory(prefix=f"rk1-kt-{label}-") as tmp, open(out / f"{label}.serial.log", "wb") as log:
        scratch = Path(tmp)
        disk = scratch / "rootfs.img"
        fsck.prepare(rootfs, disk, scratch, password)
        req = ["mkdir /root/rtb", "mkdir /root/io"]
        for f in sorted(bundle.iterdir()):
            req += [f"write {f} /root/rtb/{f.name}", f"set_inode_field /root/rtb/{f.name} uid 0",
                    f"set_inode_field /root/rtb/{f.name} gid 0",
                    f"set_inode_field /root/rtb/{f.name} mode {'0100755' if f.name == 'rk1-rtbench' else '0100644'}"]
        qemu.debugfs(disk, *req, write=True)
        kernel = qemu.kernel_args(image, "-", "console=ttyAMA0 root=/dev/vda rw rootwait "
                                              "systemd.mask=serial-getty@ttyS2.service systemd.show_status=yes panic=-1")
        command = ["qemu-system-aarch64", "-nodefaults", "-machine", "virt,gic-version=3,virtualization=on",
                   "-cpu", "cortex-a72", "-smp", "4", "-m", "2048", "-display", "none", "-monitor", "none",
                   "-serial", "stdio", "-nic", "none", "-no-reboot", *kernel,
                   "-drive", f"file={disk},if=none,format=raw,id=root", "-device", "virtio-blk-device,drive=root",
                   "-device", "virtio-rng-device"]
        con = fsck.start(command, log, f"{label}: boot")
        if fsck.login_or_exit(con) != "login":
            raise SystemExit(f"{label}: no login prompt")
        con.send(b"root\r")
        con.expect(rb"Password:", 30)
        con.send(password.encode() + b"\r")
        con.expect(rb"\]# ", 60)
        # Both bundled modules are byte-identical (same config and symbol versions); either loads.
        con.send(b"systemctl is-system-running --wait >/dev/null; uname -v; "
                 b"ps -eo comm,cls,rtprio | grep -E '^(ktimers|ksoftirqd)/0 '; "
                 b"insmod $(ls /root/rtb/*.ko | head -1); echo RK1-MOD-$((1+1)) $(lsmod | grep -c rk1_rtbench)\r")
        con.expect(rb"RK1-MOD-2 1\r?\n", 240)
        for soft in (0, 80):
            con.send(f"/root/rtb/rk1-rtbench run --out /root/run-{soft} {PLAN} --soft-priority {soft} 2>/dev/null "
                     f"| grep -a case_end; echo RK1-CMP-{soft} rc=$((PIPESTATUS[0]+0))\r".encode())
            m = con.expect(re.compile(rb"RK1-CMP-%d rc=(\d+)\r?\n" % soft), 1200)
            seen = ANSI.sub(b"", bytes(con.seen))
            block = seen[seen.rfind(f"--soft-priority {soft} 2>/dev/null".encode()):]
            cases = [json.loads(x) for x in CASE.findall(block)]
            result["runs"][str(soft)] = {"runner_exit": int(m[1]), "cases": cases}
        con.send(b"systemctl poweroff\r")
        con.close(180)
        text = log.name
    serial = ANSI.sub(b"", Path(text).read_bytes())
    result["uname_v"] = (re.search(rb"#1 SMP PREEMPT_RT [^\r\n]*UTC", serial) or [b""])[0].decode()
    result["timer_threads"] = sorted(set(m.decode() for m in re.findall(rb"^(k(?:timers|softirqd)/0 +\w+ +[\d-]+)", serial, re.M)))
    result["kernel_faults"] = [m.group(0).decode(errors="replace") for m in qemu.KERNEL_FAULT.finditer(serial)]
    return result


def main():
    out, rootfs, bundle = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3])
    kernels = dict(a.split("=", 1) for a in sys.argv[4:])
    out.mkdir(parents=True, exist_ok=True)
    results, errors = {}, {}

    def worker(label, image):
        try:
            results[label] = one(label, Path(image), rootfs, bundle, out)
        except BaseException as e:   # SystemExit from the console helpers too
            errors[label] = repr(e)

    threads = [threading.Thread(target=worker, args=kv) for kv in kernels.items()]
    for t in threads:
        t.start()
    for t in threads:
        t.join()
    report = {"plan": PLAN, "machine": "QEMU virt, 4 x Cortex-A72 (TCG), 2 GiB", "kernels": results, "errors": errors}
    (out / "compare.json").write_text(json.dumps(report, indent=1) + "\n")
    rows = []
    for label, r in results.items():
        for soft, run in r["runs"].items():
            for c in run["cases"]:
                name = (c.get("file") or "").split("/")[-1].split("-")   # 001-idle-soft-1000us-r1.json
                for g, s in c.get("groups", {}).items():
                    rows.append((label, int(soft), f"{name[1]}/{name[2]}" if len(name) > 2 else c.get("index"), g, s))
    print(json.dumps({"errors": errors, "kernels": {k: {"uname_v": v["uname_v"], "timer_threads": v["timer_threads"],
                                                         "faults": v["kernel_faults"]} for k, v in results.items()}}, indent=1))
    for label, soft, idx, g, s in rows:
        print(f"{label:8s} soft_prio={soft:2d} {idx:13s} {g}: p99.9={s.get('nd_p999_us')} us max={s.get('max_nodeep_us')} us "
              f"skipped={s.get('skipped')} samples={s.get('samples')}")
    sys.exit(1 if errors else 0)


if __name__ == "__main__":
    main()
