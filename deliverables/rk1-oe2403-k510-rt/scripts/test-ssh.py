"""Boot a private test copy twice. Run via unshare -Urn. No credentials are logged."""
from pathlib import Path
import getpass
import hashlib
import os
import pexpect
import secrets
import shutil
import subprocess as sp
import sys
import tempfile
import time


def check(ok, problem):
    if not ok:
        raise RuntimeError(problem)


def run(*args):
    return sp.check_output(args, text=True).strip()


def fixture(image, folder):
    disk = folder / "test.ext4"
    shutil.copyfile(image, disk)
    print("Source SHA-256", hashlib.file_digest(image.open("rb"), "sha256").hexdigest())

    def edit(path, old, new, mode):
        def debug(cmd):
            return sp.check_output(["debugfs", "-w", "-R", cmd, disk], text=True, stderr=sp.DEVNULL)
        text = debug("cat " + path)
        check(text.count(old) == 1, "bad fixture " + path)
        src = folder / Path(path).name
        src.write_text(text.replace(old, new))
        debug("rm " + path)
        debug(f"write {src} {path}")
        debug(f"set_inode_field {path} mode {mode}")
        check(debug("cat " + path) == src.read_text(), "fixture write")

    # Only substitute the absent hardware identities and console on virt.
    edit("/etc/init.d/rk1-network",
         'readlink -f "/sys/class/net/$1/device/of_node" 2>/dev/null || :',
         '''case "$(cat "/sys/class/net/$1/address")" in
        52:54:00:aa:00:11) echo "fixture GMAC1 $1" >&2; echo /mock/ethernet@fe1c0000 ;;
        52:54:00:aa:00:10) echo /mock/ethernet@fe1b0000 ;;
    esac''', "0100755")
    edit("/etc/inittab", "ttyS2::respawn:/sbin/getty 1500000 ttyS2",
         "ttyAMA0::respawn:/sbin/getty 115200 ttyAMA0", "0100644")
    return disk


def vm(kernel, disk, reverse):
    args = ["qemu-system-aarch64", "-machine", "virt,gic-version=3", "-cpu", "max",
            "-m", "1024", "-smp", "2", "-accel", "tcg,thread=multi", "-display", "none",
            "-monitor", "none", "-no-reboot", "-kernel", kernel, "-append",
            "console=ttyAMA0,115200 root=/dev/vda rw rootwait rootfstype=ext4 random.trust_cpu=on",
            "-drive", f"file={disk},format=raw,if=none,id=sys", "-device", "virtio-blk-pci,drive=sys",
            "-netdev", "user,id=dbg,restrict=on,net=192.168.137.0/24,host=192.168.137.1,"
                       "hostfwd=tcp:127.0.0.1:2222-192.168.137.100:22",
            "-netdev", "user,id=peer,restrict=on,net=10.11.12.0/24"]
    nics = ["virtio-net-pci,romfile=,netdev=dbg,mac=52:54:00:aa:00:11",
            "virtio-net-pci,romfile=,netdev=peer,mac=52:54:00:aa:00:10"]
    for nic in reversed(nics) if reverse else nics:
        args += ["-device", nic]
    args += ["-serial", "file:" + str(disk.parent / f"serial-{int(reverse)}.log")]
    return sp.Popen(args, stdin=sp.DEVNULL)


def wait_for_server(proc, known, timeout=120):
    deadline = time.monotonic() + timeout
    while proc.poll() is None and time.monotonic() < deadline:
        time.sleep(2)
        scan = sp.run(["ssh-keyscan", "-4", "-T", "4", "-p", "2222", "-t", "ed25519", "127.0.0.1"],
                      capture_output=True, text=True)
        if scan.returncode == 0 and " ssh-ed25519 " in scan.stdout:
            if known.exists():
                check(known.read_text() == scan.stdout, "host identity changed")
                print("PASS Ed25519 host key retained")
            else:
                known.write_text(scan.stdout)
                print("PASS first boot created Ed25519 host key")
            return
    raise RuntimeError("guest SSH unavailable")


def ssh(known, password, action, new=None, *, orderly_reboot=False):
    args = ["-F", "/dev/null", "-tt", "-p", "2222", "-oIdentityAgent=none",
            "-oPubkeyAuthentication=no", "-oPreferredAuthentications=password",
            "-oNumberOfPasswordPrompts=1", "-oStrictHostKeyChecking=yes",
            "-oGlobalKnownHostsFile=/dev/null", "-oUserKnownHostsFile=" + str(known),
            "root@127.0.0.1"]
    if action == "no-tty":
        args[2] = "-T"
        args += ["echo RK1_UNEXPECTED_COMMAND"]
    if action == "check":
        args += ["""set -e
test "$(id -u)" = 0
test "$(cat /sys/class/net/eth0/address)" = 52:54:00:aa:00:11
test "$(cat /sys/class/net/eth1/address)" = 52:54:00:aa:00:10
test "$(cat /sys/class/net/eth1/operstate)" = down
test -z "$(ip -o address show dev eth1)"
test "$(ip -o -4 address show dev eth0 | awk '{print $4}')" = 192.168.137.100/24
ip -4 route show default | grep -q '^default via 192.168.137.1 dev eth0'
awk -F: '$1 == "root" {exit !($3 > 0)}' /etc/shadow
/usr/sbin/sshd -t
policy() {
    /usr/sbin/sshd -T -C "user=$1,host=host,addr=192.168.137.1,laddr=$2,lport=22"
}
policy root 192.168.137.100 | grep -qx 'passwordauthentication yes'
policy root 192.168.137.100 | grep -qx 'permitrootlogin yes'
policy root 192.168.7.2 | grep -qx 'passwordauthentication no'
policy nobody 192.168.137.100 | grep -qx 'passwordauthentication no'
echo RK1_GUEST_CHECK_OK
sync
""" + ("systemctl reboot" if orderly_reboot else "/sbin/reboot -f")]
    child = pexpect.spawn("ssh", args, encoding="utf-8", timeout=45, echo=False)
    try:
        child.expect("(?i)password:")
        child.sendline(password)
        if action == "no-tty":
            child.expect(pexpect.EOF)
            check("RK1_UNEXPECTED_COMMAND" not in child.before and
                  "password" in child.before.lower(), "expired account ran command without TTY")
            print("PASS no remote command before password change")
        elif action == "reject":
            child.expect("Permission denied")
            child.expect(pexpect.EOF)
            print("PASS old temporary password rejected")
        elif action == "change":
            prompts = ["(?i)(?:current|old).*?password:", "(?i)retype new password:",
                       "(?i)new password:", "Permission denied", pexpect.EOF, r"rk3588-fc [^\r\n]*# "]
            asked = []
            for _ in range(8):
                idx = child.expect(prompts)
                if idx in (4, 5):
                    break
                check(idx != 3, "temporary password denied")
                asked.append(idx)
                child.sendline(password if idx == 0 else new)
            check(asked == [0, 2, 1] and idx == 5, "password change failed")
            child.sendline("exit")
            child.expect(pexpect.EOF)
            print("PASS forced current/new/retype prompts, then interactive shell")
        else:
            child.expect("RK1_GUEST_CHECK_OK")
            child.expect(pexpect.EOF)
            print("PASS new root password, expiry cleared, sshd -t / -T, GMAC1 eth0 /24, GMAC0 down")
    except (pexpect.TIMEOUT, pexpect.EOF) as exc:
        # No pexpect transcripts: even failures must never log passwords.
        raise RuntimeError("SSH interaction failed at " + action + " " + type(exc).__name__) from None
    finally:
        child.close(force=True)


def main():
    kernel, image, folder = map(lambda arg: Path(arg).resolve(strict=True), sys.argv[1:])
    check(run("ip", "-o", "link", "show").splitlines()[0].startswith("1: lo:") and
          len(run("ip", "-o", "link", "show").splitlines()) == 1, "use unshare -Urn")
    sp.run(["ip", "link", "set", "lo", "up"], check=True)
    initial = getpass.getpass() if sys.stdin.isatty() else sys.stdin.readline().rstrip("\n")
    check(initial, "supply initial password on stdin")
    replacement = "Q8!" + secrets.token_hex(14) + "z"
    print(run("qemu-system-aarch64", "--version").splitlines()[0])
    print("QEMU kernel SHA-256", hashlib.file_digest(kernel.open("rb"), "sha256").hexdigest())
    with tempfile.TemporaryDirectory(dir=folder) as work:
        root = Path(work)
        disk = fixture(image, root)
        known = root / "known_hosts"
        for reverse in (True, False):
            proc = vm(kernel, disk, reverse)
            serial = root / f"serial-{int(reverse)}.log"
            try:
                wait_for_server(proc, known)
                first = next(s.strip() for s in serial.read_text(errors="replace").splitlines()
                             if "fixture GMAC1" in s)
                check(first.endswith("eth1" if reverse else "eth0"), "unexpected enumeration")
                print("PASS initial", first)
                if reverse:
                    ssh(known, initial, "no-tty")
                    ssh(known, initial, "change", replacement)
                    ssh(known, initial, "reject")
                ssh(known, replacement, "check")
                check(proc.wait(timeout=30) == 0, "guest reboot")
            except BaseException:
                if serial.exists():
                    shutil.copyfile(serial, folder / "failed-guest.log")
                raise
            finally:
                if proc.poll() is None:
                    proc.kill()
                    proc.wait()
    print("PASS two boots on a disposable copy, simulated NIC identities, no RK3588 hardware test")


if __name__ == "__main__":
    main()
