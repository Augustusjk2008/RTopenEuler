#!/usr/bin/env python3
"""Destructive cases run exclusively on a private sparse file in an isolated netns."""
import hashlib
import importlib.util
from pathlib import Path
import re
import secrets
import shutil
import subprocess as sp
import sys
import tempfile
import time

import pexpect

spec = importlib.util.spec_from_file_location("ssh_test", Path(__file__).resolve().parents[1] / "test-ssh.py")
v3 = importlib.util.module_from_spec(spec)
spec.loader.exec_module(v3)
check = v3.check
ROOT = 80 * 1024**2
DATA = 640 * 1024**2
MARK = b"RK1 V5 persistence test\n"
SHA = hashlib.sha256(MARK).hexdigest()
PART = "3708741d-9c5e-5128-a6ca-2422d04819b7"


def fixture(src, folder, password):
    image = folder / "fixture.ext4"
    shutil.copyfile(src, image)

    def debug(cmd):
        return sp.check_output(["debugfs", "-w", "-R", cmd, image], stderr=sp.DEVNULL, text=True)

    def edit(name, replace, mode="0100755"):
        original = debug("cat " + name)
        changed = replace(original)
        check(original and original != changed, "fixture input " + name)
        temp = folder / "edit"
        temp.write_text(changed)
        debug("rm " + name)
        debug(f"write {temp} {name}")
        debug(f"set_inode_field {name} mode {mode}")
        check(debug("cat " + name) == changed, "fixture edit " + name)
        temp.unlink()

    # A disposable password keeps image credentials out of this test.
    digest = sp.check_output(["openssl", "passwd", "-6", "-stdin"], input=password + "\n", text=True).strip()
    edit("/etc/shadow", lambda text: "".join(
        "root:" + digest + ":" + line.split(":", 2)[2] if line.startswith("root:") else line
        for line in text.splitlines(True)), "0100600")
    edit("/usr/libexec/rk1-data", lambda text: text.replace("^mmcblk[0-9]+$", "^vda$").replace(
        "prefix=/dev/${name}p", "prefix=/dev/${name}"))
    edit("/usr/libexec/rk1-network", lambda text: text.replace(
        'readlink -f "/sys/class/net/$1/device/of_node" 2>/dev/null || :',
        '''case "$(cat "/sys/class/net/$1/address")" in
        52:54:00:aa:00:11) echo /mock/ethernet@fe1c0000 ;;
        52:54:00:aa:00:10) echo /mock/ethernet@fe1b0000 ;;
    esac'''))
    return image


def fault_image(root, folder, case):
    test = folder / (case + ".ext4")
    shutil.copyfile(root, test)

    def edit(cmd):
        sp.run(["debugfs", "-w", "-R", cmd, test], check=True)

    edit("rm /sbin/fsck.ext4")
    if case != "missing-checker":
        fixture = folder / "fsck.ext4"
        if case == "data-error":
            fixture.write_text('#!/bin/sh\nfor a do [ "$a" != /dev/vda4 ] || exit 8; done\nexec /sbin/e2fsck "$@"\n')
        else:
            rc = {"operational-error": 8, "reboot-required": 2}[case]
            fixture.write_text(f"#!/bin/sh\nexit {rc}\n")
        edit(f"write {fixture} /sbin/fsck.ext4")
        edit("set_inode_field /sbin/fsck.ext4 mode 0100755")
    return test


def flash(bundle, disk, root):
    # Do not truncate the virtual eMMC on reflash.
    with disk.open("r+b") as stream, (bundle / "images/rk1-base.wic").open("rb") as wic:
        shutil.copyfileobj(wic, stream, 1024**2)
        check(stream.tell() < DATA, "upgrade extends into data")
        stream.seek(ROOT)
        with root.open("rb") as src:
            shutil.copyfileobj(src, stream, 1024**2)


def vm(kernel, disk, log, reverse):
    args = ["qemu-system-aarch64", "-machine", "virt,gic-version=3", "-cpu", "max",
            "-m", "1024", "-smp", "3", "-accel", "tcg,thread=multi", "-display", "none",
            "-monitor", "none", "-no-reboot", "-kernel", kernel, "-append",
            f"console=ttyAMA0,115200 root=PARTUUID={PART} rootfstype=ext4 rootwait ro "
            "cgroup.memory=nokmem net.ifnames=0 random.trust_cpu=on systemd.log_target=console "
            "systemd.show_status=yes systemd.mask=serial-getty@ttyS2.service",
            "-drive", f"file={disk},format=raw,if=none,id=sys", "-device", "virtio-blk-pci,drive=sys",
            "-netdev", "user,id=dbg,restrict=on,net=192.168.137.0/24,host=192.168.137.1,"
                       "hostfwd=tcp:127.0.0.1:2222-192.168.137.100:22",
            "-netdev", "user,id=peer,restrict=on,net=10.11.12.0/24"]
    nics = ["virtio-net-pci,romfile=,netdev=dbg,mac=52:54:00:aa:00:11",
            "virtio-net-pci,romfile=,netdev=peer,mac=52:54:00:aa:00:10"]
    for nic in reversed(nics) if reverse else nics:
        args += ["-device", nic]
    return sp.Popen(args + ["-serial", "file:" + str(log)], stdin=sp.DEVNULL)


def remote(known, password, body):
    args = ["-F", "/dev/null", "-p", "2222", "-oIdentityAgent=none", "-oPubkeyAuthentication=no",
            "-oPreferredAuthentications=password", "-oNumberOfPasswordPrompts=1",
            "-oStrictHostKeyChecking=yes", "-oGlobalKnownHostsFile=/dev/null",
            "-oUserKnownHostsFile=" + str(known), "root@127.0.0.1", "set -ex\n" + body]
    child = pexpect.spawn("ssh", args, timeout=150, echo=False, encoding="utf-8")
    try:
        child.expect("(?i)password:")
        child.sendline(password)
        child.expect(pexpect.EOF)
        print(child.before.strip())
        child.close()
        check(child.exitstatus == 0, "guest command failed")
    except (pexpect.TIMEOUT, pexpect.EOF):
        raise RuntimeError("Guest SSH timeout or disconnect") from None
    finally:
        child.close(force=True)


BASIC = r"""
test "$(cat /proc/1/comm)" = systemd
test "$(date -u +%s)" -gt 86400
test -e /run/rk1-root-checked
for service in systemd-fsck-root systemd-remount-fs rk1-network; do systemctl is-active "$service"; done
findmnt -nr -M / -t ext4 -O rw
journalctl -b --no-pager -o short-monotonic -u systemd-fsck-root -u systemd-remount-fs -u rk1-data
test "$(rk1-rtbench version)" = 1.5.0
modinfo -F vermagic /lib/modules/5.10.0-openeuler-rk1-v5/extra/rk1_rtbench.ko | grep '^5.10.0-openeuler-rk1-v5 '
"""
READY = r"""
systemctl is-active data.mount
/usr/libexec/rk1-data-ready
systemctl is-active rk1-data-ready.service
journalctl -b --no-pager -t rk1-fsck | grep -E 'RK1 fsck data exit [01]$'
findmnt -nr -M /data
test "$(cat /sys/class/block/vda4/start)" = 1310720
systemctl --failed --no-pager
test -z "$(systemctl --failed --no-legend --no-pager)"
for cmd in sha256sum insmod rmmod lsmod tail setsid nohup kill mkdir pgrep; do command -v "$cmd"; done
"""
VERIFY = f"echo '{SHA}  /data/v5-test' | sha256sum -c -\n"


def main(kernel, bundle, logs):
    check(v3.run("ip", "-o", "link", "show").count("\n") == 0 and
          v3.run("ip", "-o", "link", "show").startswith("1: lo:"), "run via unshare -Urn")
    sp.run(["ip", "link", "set", "lo", "up"], check=True)
    logs.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(prefix="rk1-v5-guest-") as directory:
        folder = Path(directory)
        disk = folder / "guest.raw"
        with disk.open("xb") as stream:
            stream.truncate(1792 * 1024**2)
        initial = "K5!" + secrets.token_hex(15) + "z"
        replacement = "R8!" + secrets.token_hex(15) + "z"
        root = fixture(bundle / "rockdev/rootfs.img", folder, initial)
        known = folder / "known_hosts"
        faults = ("operational-error", "reboot-required", "missing-checker")
        for test in ("first", "reboot", "unclean", "reflash", "data-error", "foreign", *faults):
            print("QEMU", test)
            if test not in ("reboot", "unclean"):
                if test == "foreign":
                    with disk.open("r+b") as stream:
                        stream.seek(DATA + 1024 + 120)
                        stream.write(b"other")
                flash(bundle, disk, fault_image(root, folder, test) if test in ("data-error", *faults) else root)
                known.unlink(missing_ok=True)
            log = logs / (test + ".log")
            proc = vm(kernel, disk, log, test in ("first", "unclean"))
            try:
                if test == "reboot-required":
                    check(proc.wait(timeout=80) == 0, "reboot required")
                    text = log.read_text(errors="replace")
                    check("reboot: Restarting system" in text and "EXT4-fs (vda3): re-mounted" not in text,
                          "fsck return 2 must reboot")
                    print("PASS root fsck requested reboot")
                    continue
                if test in faults:
                    for _ in range(75):
                        time.sleep(1)
                        text = log.read_text(errors="replace")
                        if "Emergency Mode" in text and "systemd-fsck-root.service" in text:
                            break
                    check("Emergency Mode" in text and "systemd-fsck-root.service" in text
                          and "EXT4-fs (vda3): re-mounted" not in text and "sshd@" not in text,
                          "failed root check must block remount and normal boot")
                    print("PASS", test, "emergency recovery")
                    continue
                v3.wait_for_server(proc, known, timeout=240)
                serial = re.sub(r"\x1b\[[0-9;]*m", "", log.read_text(errors="replace"))
                order = [serial.index(item) for item in ("Mounted root (ext4 filesystem) readonly",
                         "Finished File System Check on Root Device", "EXT4-fs (vda3): re-mounted")]
                check(order == sorted(order), "expected read-only root, fsck, then read-write remount")
                if test in ("first", "reflash", "data-error", "foreign"):
                    if test == "first":
                        v3.ssh(known, initial, "no-tty")
                    v3.ssh(known, initial, "change", replacement)
                    v3.ssh(known, initial, "reject")
                if test == "data-error":
                    remote(known, replacement, BASIC + """
test -b /dev/vda4
journalctl -b --no-pager -t rk1-fsck | grep 'RK1 fsck data exit 8'
if findmnt -rn -M /data || touch /data/must-fail || /usr/libexec/rk1-data-ready; then exit 1; fi
""")
                elif test == "foreign":
                    remote(known, replacement, BASIC + """
if findmnt -rn -M /data || touch /data/must-fail; then exit 1; fi
test ! -e /data/must-fail
test ! -b /dev/vda4
if rk1-data-init --initialize-blank; then exit 1; fi
test ! -b /dev/vda4
""")
                elif test == "first":
                    remote(known, replacement, BASIC + """
test ! -b /dev/vda4
if touch /data/must-fail; then exit 1; fi
rk1-data-init --initialize-blank
""" + READY + "echo 'RK1 V5 persistence test' > /data/v5-test\nsync\n" + VERIFY)
                else:
                    remote(known, replacement, BASIC + READY + VERIFY)
                if test == "reboot":
                    # Abrupt termination, with the committed marker already synced.
                    continue
                v3.ssh(known, replacement, "check", orderly_reboot=True)
                check(proc.wait(timeout=120) == 0, "guest reboot")
                if test in ("first", "unclean", "reflash"):
                    serial = log.read_text(errors="replace")
                    check("Unmounted" in serial and "/data" in serial and "Restarting system" in serial,
                          "expected orderly shutdown")
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait()
    print("PASS QEMU V5 userspace, simulated reflash and recovery. No board timing measurements.")


if __name__ == "__main__":
    main(*map(lambda s: Path(s).resolve(), sys.argv[1:]))
