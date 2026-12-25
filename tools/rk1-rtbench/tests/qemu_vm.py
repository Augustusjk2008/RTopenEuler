#!/usr/bin/env python3
"""Boot the RK1 release userspace in QEMU with SSH on the debug-port address, for end-to-end tests.

The root filesystem is copied to a disposable file. Only the copy is changed: a known root
password, the first-boot marker and a ttyAMA0 getty (the board console is ttyS2). Two virtio
NICs on isolated user networks: the first becomes eth1 (debug port, 192.168.137.100 via the
shipped NetworkManager profile) and its SSH port is forwarded to 127.0.0.1:<port>, so the
shipped sshd rule allowing password login on that address is exercised as on the board.
The QEMU monitor (hmp(), set_link()) can take either card's link down, as a cable fault would.

Images from 20261218-2036 on bind that profile to the board's GMAC1 (udev ID_PATH
platform-fe1c0000.ethernet) instead of the name eth1; the copy gets the path of the first virtio card
instead, so the address lands on the same card as before.

Images from 20261218-1147 on boot without an initrd (pass initrd "-"): the kernel mounts the copy
read-only, systemd checks it and remounts it read-write, using an fstab for the QEMU disk.
Images from 20261225-2000 on (recognised by RT_SYSCTL) also get that image's skew_tick=1 rodata=on.
"""
import re
import selectors
import socket
import subprocess
import tempfile
import time
from pathlib import Path

DROPIN = "/etc/systemd/system/serial-getty@ttyS2.service.d/baud.conf"
PROFILE = "/etc/NetworkManager/system-connections/debug-eth1.nmconnection"
BOARD_PATH = "path=platform-fe1c0000.ethernet"
RT_SYSCTL = "/etc/sysctl.d/90-rk1-rt.conf"
# QEMU's virt machine plugs the n-th virtio -device into the transport at 0x0a000000 + (31 - n) * 0x200:
# virtio-blk n=0, virtio-rng n=1, the debug card n=2.
DEBUG_CARD_PATH = f"path=platform-{0x0a000000 + (31 - 2) * 0x200:x}.virtio_mmio"


def _run(*args, **kw):
    return subprocess.run([str(a) for a in args], check=True, capture_output=True, text=True, **kw).stdout


def _debugfs(image, *requests):
    subprocess.run(["debugfs", "-w", "-f", "-", str(image)], input="\n".join(requests) + "\n",
                   capture_output=True, text=True, check=True)


def _read(image, path):
    return subprocess.run(["debugfs", "-R", f"cat {path}", str(image)], capture_output=True, check=True).stdout


def _free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


class RK1VM:
    def __init__(self, image, initrd, rootfs, password, smp=4, mem_mb=2048, log=None, append=""):
        self.image, self.rootfs = Path(image), Path(rootfs)
        self.initrd = None if str(initrd) == "-" else Path(initrd)
        self.password, self.smp, self.mem_mb = password, smp, mem_mb
        self.append = append   # extra kernel command line, e.g. "isolcpus=2-3"
        self.log_path = Path(log) if log else None
        self.board_args = ""   # command-line parameters of newer images, see _prepare()
        self.port = _free_port()
        self.tmp = None
        self.proc = None
        self.serial = bytearray()

    def _prepare(self, copy):
        _run("cp", "--sparse=always", self.rootfs, copy)
        scratch = Path(self.tmp.name)
        shadow = _read(copy, "/etc/shadow").decode()
        hashed = _run("openssl", "passwd", "-6", "-stdin", input=self.password).strip()
        (scratch / "shadow").write_text(re.sub(r"^root:[^:]*:", f"root:{hashed}:", shadow, flags=re.M))
        (scratch / "baud.conf").write_bytes(_read(copy, DROPIN))
        (scratch / "empty").write_text("")
        getty = "/etc/systemd/system/serial-getty@ttyAMA0.service.d"
        req = [f"mkdir {getty}", f"write {scratch / 'baud.conf'} {getty}/baud.conf",
               "rm /etc/shadow", f"write {scratch / 'shadow'} /etc/shadow", "set_inode_field /etc/shadow mode 0100000",
               f"write {scratch / 'empty'} /etc/rk1-enrolled"]
        paths = [getty, f"{getty}/baud.conf", "/etc/shadow", "/etc/rk1-enrolled"]
        self.board_args = " skew_tick=1 rodata=on" if _read(copy, RT_SYSCTL) else ""
        profile = _read(copy, PROFILE).decode()
        if BOARD_PATH in profile.splitlines():
            (scratch / "profile").write_text(profile.replace(BOARD_PATH, DEBUG_CARD_PATH))
            req += [f"rm {PROFILE}", f"write {scratch / 'profile'} {PROFILE}", f"set_inode_field {PROFILE} mode 0100600"]
            paths.append(PROFILE)
        if self.initrd is None:
            # The shipped root line on the QEMU disk; the board's FAT /boot and /data do not exist here.
            root = [l.split() for l in _read(copy, "/etc/fstab").decode().splitlines() if l.split()[1:2] == ["/"]]
            (scratch / "fstab").write_text(" ".join(["/dev/vda"] + root[0][1:]) + "\n")
            req += ["rm /etc/fstab", f"write {scratch / 'fstab'} /etc/fstab", "set_inode_field /etc/fstab mode 0100644"]
            paths.append("/etc/fstab")
        for path in paths:
            req += [f"set_inode_field {path} uid 0", f"set_inode_field {path} gid 0"]
        _debugfs(copy, *req)

    def start(self, timeout=420):
        self.tmp = tempfile.TemporaryDirectory(prefix="rk1-rtbench-vm-")
        copy = Path(self.tmp.name) / "rootfs.img"
        self.monitor = Path(self.tmp.name) / "monitor.sock"
        self._prepare(copy)
        other = _free_port()
        cmd = [
            "qemu-system-aarch64", "-nodefaults", "-machine", "virt,gic-version=3,virtualization=on",
            "-cpu", "cortex-a76", "-smp", str(self.smp), "-m", str(self.mem_mb), "-display", "none",
            "-monitor", f"unix:{self.monitor},server=on,wait=off",
            "-serial", "stdio", "-no-reboot", "-kernel", str(self.image),
            *(["-initrd", str(self.initrd)] if self.initrd else []),
            "-drive", f"file={copy},if=none,format=raw,id=root", "-device", "virtio-blk-device,drive=root",
            "-device", "virtio-rng-device",
            # virtio-mmio devices probe in reverse order: the card added last becomes eth0.
            "-netdev", f"user,id=dbg,restrict=on,net=192.168.137.0/24,host=192.168.137.1,"
                       f"hostfwd=tcp:127.0.0.1:{self.port}-192.168.137.100:22",
            "-device", "virtio-net-device,netdev=dbg,mac=52:54:00:13:71:00",
            "-netdev", f"user,id=other,restrict=on,hostfwd=tcp:127.0.0.1:{other}-10.0.2.15:22",
            "-device", "virtio-net-device,netdev=other,mac=52:54:00:00:00:02",
            "-append", ("console=ttyAMA0 root=/dev/vda rw rootwait rd.fstab=no fstab=no " if self.initrd else
                        "console=ttyAMA0 root=/dev/vda ro rootwait rootfstype=ext4 cpufreq.default_governor=performance "
                        "cgroup.memory=nokmem ")
                       + "systemd.mask=serial-getty@ttyS2.service systemd.show_status=yes panic=-1"
                       + self.board_args + (" " + self.append if self.append else ""),
        ]
        self.proc = subprocess.Popen(cmd, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, bufsize=0)
        self.sel = selectors.DefaultSelector()
        self.sel.register(self.proc.stdout, selectors.EVENT_READ)
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            self.pump(1)
            if b"rk1 login:" in self.serial and self._ssh_banner():
                return self
            if self.proc.poll() is not None:
                self.stop()
                raise RuntimeError("QEMU exited during boot")
        self.stop()   # no QEMU left behind
        raise RuntimeError("guest did not reach SSH")

    def hmp(self, command, timeout=10):
        """Run one QEMU human monitor command and return its output."""
        with socket.socket(socket.AF_UNIX) as s:
            s.settimeout(timeout)
            s.connect(str(self.monitor))
            buf = b""
            while not buf.endswith(b"(qemu) "):
                buf += s.recv(4096)
            s.sendall(command.encode() + b"\n")
            buf = b""
            while not buf.endswith(b"(qemu) "):
                buf += s.recv(4096)
        return buf.decode(errors="replace")

    def set_link(self, netdev, up):
        """Link of a guest card: "dbg" (debug port, eth1, carries SSH) or "other" (eth0)."""
        return self.hmp(f"set_link {netdev} {'on' if up else 'off'}")

    def _ssh_banner(self):
        try:
            with socket.create_connection(("127.0.0.1", self.port), timeout=3) as s:
                s.settimeout(5)
                return s.recv(64).startswith(b"SSH-")
        except OSError:
            return False

    def pump(self, timeout):
        if self.proc and self.sel.select(timeout=timeout):
            data = self.proc.stdout.read(65536)
            if data:
                self.serial.extend(data)
                if self.log_path:
                    with self.log_path.open("ab") as f:
                        f.write(data)

    def stop(self):
        if self.proc and self.proc.poll() is None:
            try:
                self.proc.stdin.write(b"\r")
                self.proc.stdin.flush()
            except OSError:
                pass
            self.proc.terminate()
            try:
                self.proc.wait(timeout=20)
            except subprocess.TimeoutExpired:
                self.proc.kill()
        if self.tmp:
            self.tmp.cleanup()

    def kernel_faults(self):
        pat = re.compile(rb"\] (?:BUG: |kernel BUG at |Internal error: Oops|WARNING: CPU: |Kernel panic|"
                         rb"Unable to handle kernel|INFO: rcu_\w+ detected stalls)")
        return [m.group(0).decode(errors="replace") for m in pat.finditer(bytes(self.serial))]
