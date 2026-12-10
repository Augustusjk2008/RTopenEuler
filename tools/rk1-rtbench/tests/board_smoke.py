#!/usr/bin/env python3
"""Smoke-test the board bundle in the RK1 QEMU guest: info, module load, a short run of every backend."""
import json
import secrets
import sys
import time
from pathlib import Path

import paramiko

sys.path.insert(0, str(Path(__file__).resolve().parent))
from qemu_vm import RK1VM  # noqa: E402

ROOT = Path(__file__).resolve().parents[3]
BUNDLE = Path(__file__).resolve().parents[1] / "desktop/board-bundle"


def sh(client, cmd, timeout=600, check=True):
    _, out, err = client.exec_command(cmd, timeout=timeout)
    rc = out.channel.recv_exit_status()
    o, e = out.read().decode(), err.read().decode()
    if check and rc:
        raise RuntimeError(f"{cmd!r} -> {rc}\n{o}\n{e}")
    return rc, o, e


def main():
    password = secrets.token_urlsafe(12) + "Aa3!"
    kout = ROOT / "tmp/rk1-20261207-1327/kernel-build/out"
    vm = RK1VM(kout / "arch/arm64/boot/Image", ROOT / "tmp/rk1-20261207-1327/rootfs/initrd.img",
               ROOT / "tmp/rk1-20261207-1327/rootfs/rootfs.img", password, log=sys.argv[1] if len(sys.argv) > 1 else None)
    vm.start()
    try:
        c = paramiko.SSHClient()
        c.set_missing_host_key_policy(paramiko.AutoAddPolicy())
        c.connect("127.0.0.1", port=vm.port, username="root", password=password, allow_agent=False, look_for_keys=False, timeout=30)
        sh(c, "mkdir -p /data/rk1-rtbench/bin")
        sftp = c.open_sftp()
        manifest = json.loads((BUNDLE / "manifest.json").read_text())
        for n in list(manifest["files"]) + ["manifest.json"]:
            sftp.put(str(BUNDLE / n), f"/data/rk1-rtbench/bin/{n}")
        sftp.chmod("/data/rk1-rtbench/bin/rk1-rtbench", 0o755)
        uts = sh(c, "uname -v")[1].strip()
        ko = next(m["file"] for m in manifest["modules"] if m["kernel_uts_version"] == uts)
        print(sh(c, f"uname -v; insmod /data/rk1-rtbench/bin/{ko} && ls -l /dev/rk1-rtbench")[1])
        info = json.loads(sh(c, "/data/rk1-rtbench/bin/rk1-rtbench info")[1])
        print("info:", {k: info[k] for k in ("kernel_version", "online", "module", "cpuidle")})
        t0 = time.time()
        rc, out, err = sh(c, "/data/rk1-rtbench/bin/rk1-rtbench run --out /data/rk1-rtbench/runs/smoke "
                             "--scenarios idle,cpu,disk,idle-nodeep --backends hard,soft,rt,timerfd --seconds 3 --warmup-s 1 "
                             "--io-mib 4 --run-id smoke", timeout=900, check=False)
        print("run rc", rc, "in", round(time.time() - t0), "s; stderr:", err[-500:])
        events = [json.loads(l) for l in out.splitlines() if l.strip()]
        kinds = {}
        for e in events:
            kinds[e["type"]] = kinds.get(e["type"], 0) + 1
        print("events:", kinds)
        for e in events:
            if e["type"] == "case_end":
                print(f"  {e['index']:>2} {e['status']:<10} {e['file']:<50} {json.dumps(e['groups'])[:150]} {e['error']}")
            if e["type"] == "log":
                print("  log:", e["msg"])
        summ = json.loads(sh(c, "cat /data/rk1-rtbench/runs/smoke/summary.json")[1])
        one = json.loads(sh(c, "cat /data/rk1-rtbench/runs/smoke/cases/" + summ["cases"][0]["file"].split("/")[1])[1])
        cpu0 = next(iter(one["per_cpu"].values()))
        print("case 1 cpu:", {k: cpu0[k] for k in ("samples", "skipped", "max_ns", "class_counts", "warmup_samples")},
              "telemetry samples:", len(one["telemetry"]))
        print(sh(c, "rmmod rk1_rtbench; dmesg | grep -iE 'rk1_rtbench|BUG|Oops|WARNING' | tail -5", check=False)[1])
        c.close()
    finally:
        vm.stop()
    print("kernel faults:", vm.kernel_faults())


if __name__ == "__main__":
    main()
