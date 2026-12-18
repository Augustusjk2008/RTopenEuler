#!/usr/bin/env python3
"""Reproduce the memcg lock-order report (css_set_lock vs memcg_stock) on a lockdep kernel, and
check that cgroup.memory=nokmem removes it.

The guest creates memory cgroups whose processes leave files, dentries and sockets behind,
removes each cgroup, and frees the leftovers later (file deletion, drop_caches). Freeing
objects charged to a removed cgroup runs obj_cgroup_release(); the per-CPU object stock runs
refill_obj_stock()/drain_obj_stock(). Lockdep reports the cycle once both orders were seen.

usage: memcg-check.py IMAGE ROOTFS OUT_DIR LABEL "EXTRA KERNEL ARGS" [ROUNDS]
"""
import importlib.util
import json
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
CHURN = r"""#!/bin/bash
# Memory cgroups that leave kernel objects behind, removed before the objects are freed.
if [ -d /sys/fs/cgroup/memory ]; then CG=/sys/fs/cgroup/memory; HIER=v1
else CG=/sys/fs/cgroup; HIER=v2; echo +memory > $CG/cgroup.subtree_control; fi
mkdir -p /root/churn
for i in $(seq 1 $1); do
    d=$CG/rk1churn$i
    mkdir $d || exit 1
    bash -c "echo \$\$ > $d/cgroup.procs
             for k in \$(seq 150); do : > /root/churn/$i-\$k; done
             for k in \$(seq 40); do exec 3<>/dev/udp/127.0.0.1/9; exec 3>&-; done
             ls -R /usr/share/zoneinfo > /dev/null"
    rmdir $d
    if [ $((i % 20)) -eq 0 ]; then rm -f /root/churn/*; echo 2 > /proc/sys/vm/drop_caches; fi
done
rm -f /root/churn/*; echo 3 > /proc/sys/vm/drop_caches
kmem=$(cat $CG/memory.kmem.usage_in_bytes 2>/dev/null || grep -E '^slab ' $CG/memory.stat 2>/dev/null | cut -d' ' -f2)
echo "RK1-CHURN-DONE hier=$HIER rounds=$1 kmem=${kmem:-none} reports=$(dmesg | grep -cE 'circular locking|inconsistent lock|recursive locking|BUG:|WARNING:') debug_locks=$(grep -E 'debug_locks:' /proc/lockdep_stats | tr -d ' ')"
"""


def main():
    image, rootfs, out, label, extra = Path(sys.argv[1]), Path(sys.argv[2]), Path(sys.argv[3]), sys.argv[4], sys.argv[5]
    rounds = int(sys.argv[6]) if len(sys.argv) > 6 else 400
    out.mkdir(parents=True, exist_ok=True)
    password = secrets.token_urlsafe(12) + "Aa3!"
    append = ("console=ttyAMA0 root=/dev/vda ro rootwait rootfstype=ext4 cpufreq.default_governor=performance "
              "systemd.mask=serial-getty@ttyS2.service systemd.show_status=yes panic=-1 " + extra).strip()
    res = {"label": label, "kernel_image": str(image), "kernel_command_line": append, "rounds": rounds}
    with tempfile.TemporaryDirectory(prefix="rk1-memcg-") as tmp, open(out / f"{label}.serial.log", "wb") as log:
        scratch = Path(tmp)
        disk = scratch / "rootfs.img"
        fsck.prepare(rootfs, disk, scratch, password)
        (scratch / "churn.sh").write_text(CHURN)
        qemu.debugfs(disk, f"write {scratch / 'churn.sh'} /root/churn.sh", "set_inode_field /root/churn.sh mode 0100755",
                     "set_inode_field /root/churn.sh uid 0", "set_inode_field /root/churn.sh gid 0", write=True)
        command = ["qemu-system-aarch64", "-nodefaults", "-machine", "virt,gic-version=3,virtualization=on",
                   "-cpu", "cortex-a72", "-smp", "4", "-m", "2048", "-display", "none", "-monitor", "none",
                   "-serial", "stdio", "-nic", "none", "-no-reboot", "-kernel", str(image), "-append", append,
                   "-drive", f"file={disk},if=none,format=raw,id=root", "-device", "virtio-blk-device,drive=root",
                   "-device", "virtio-rng-device"]
        con = fsck.start(command, log, f"{label}: boot")
        if fsck.login_or_exit(con, 900) != "login":
            raise SystemExit("no login prompt")
        con.send(b"root\r")
        con.expect(rb"Password:", 60)
        con.send(password.encode() + b"\r")
        con.expect(rb"\]# ", 120)
        con.send(b"systemctl is-system-running --wait >/dev/null; cat /proc/cmdline; /root/churn.sh %d\r" % rounds)
        m = con.expect(re.compile(rb"RK1-CHURN-DONE hier=(\S+) rounds=(\d+) kmem=(\S+) reports=(\d+) debug_locks=(\S+)\r?\n"), 5400)
        res.update(hierarchy=m[1].decode(), kmem=m[3].decode(), dmesg_reports_before_shutdown=int(m[4]),
                   lockdep=m[5].decode())
        con.send(b"systemctl poweroff\r")
        res["clean_poweroff"] = con.close(600)
    serial = ANSI.sub(b"", (out / f"{label}.serial.log").read_bytes()).decode(errors="replace")
    res["lockdep_reports"] = sorted(set(re.findall(r"WARNING: possible [^\r\n]*|WARNING: inconsistent [^\r\n]*", serial)))
    res["memcg_cycle"] = "css_set_lock" in serial and "stock->lock" in serial and "circular locking" in serial
    res["other_faults"] = sorted(set(m.group(0).decode(errors="replace") for m in qemu.KERNEL_FAULT.finditer(serial.encode())))
    (out / f"{label}.json").write_text(json.dumps(res, indent=1) + "\n")
    print(json.dumps(res, indent=1))


if __name__ == "__main__":
    main()
