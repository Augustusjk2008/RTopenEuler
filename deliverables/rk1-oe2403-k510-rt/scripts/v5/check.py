"""Read the packed V5 artifacts without mounting them or executing target code."""
from importlib.util import module_from_spec, spec_from_file_location
from pathlib import Path
import re
import subprocess as sp
import sys
import tarfile

HERE = Path(__file__).resolve().parent
spec = spec_from_file_location("archive", HERE.parent / "check-rootfs.py")
archive = module_from_spec(spec)
spec.loader.exec_module(archive)
check = archive.check
RELEASE = "5.10.0-openeuler-rk1-v5"
MODULE = "/lib/modules/" + RELEASE + "/extra/rk1_rtbench.ko"


def ext(image, path):
    return archive.read_ext(image, path)


def audit(bundle, secret):
    image = bundle / "rockdev/rootfs.img"
    dtb = bundle / "base/rk3588-rk2603-rk1-linux.dtb"
    if not dtb.is_file():
        # A previously released bundle keeps its original file name.
        previous = list((bundle / "base").glob("rk3588-*-rk1-linux.dtb"))
        check(len(previous) == 1, "expected one archived RK1 DTB")
        dtb = previous[0]

    def fdt(*args):
        return sp.check_output(["fdtget", *args], text=True).strip()

    for i, maximum in enumerate((1296000000, 1608000000, 1608000000)):
        table = f"/cluster{i}-opp-table"
        rates = []
        for child in fdt("-l", dtb, table).splitlines():
            high, low = map(int, fdt("-tu", dtb, table + "/" + child, "opp-hz").split())
            rates.append((high << 32) | low)
        check(max(rates) == maximum, table)
    bus = fdt(dtb, "/aliases", "i2c2")
    sensor = bus + "/pressure@76"
    check(fdt(dtb, bus, "status") == fdt(dtb, sensor, "status") == "okay" and
          fdt(dtb, sensor, "compatible") == "meas,ms5637" and
          int(fdt("-tu", dtb, sensor, "reg")) == 0x76, "I2C2 barometer")
    print("PASS DTB OPP limits 1296/1608/1608 MHz and I2C2 MS5637 at 0x76")
    packages = {row[0]: row[-1] for row in (s.split() for s in
                (bundle / "input/rootfs.manifest").read_text().splitlines()) if row}
    check({"ethtool", "iproute2", "openssh-sshd", "openssh-keygen", "rt-tests", "systemd",
           "util-linux-fsck", "e2fsprogs-e2fsck", "e2fsprogs-mke2fs", "util-linux-lsblk",
           "util-linux-partx", "util-linux-sfdisk", "i2c-tools"} <= packages.keys(), "required packages")
    check(not {"dropbear", "kernel-vmlinux", "kdump"} & packages.keys(), "unexpected packages")
    check(packages.get("rk1-rtbench") == "1.5.0", "wrong RTBench")
    with tarfile.open(bundle / "input/rootfs.tar.gz", "r|gz") as tar:
        files = {archive.normalize(f.name): f for f in tar}
    for p in ("/sbin/init", "/sbin/fsck", "/sbin/fsck.ext4", "/sbin/e2fsck", "/sbin/mkfs.ext4",
              "/usr/bin/findmnt", "/usr/sbin/sshd", "/usr/bin/ssh-keygen", "/usr/bin/rk1-rtbench",
              "/usr/libexec/rk1-fsck", "/usr/libexec/rk1-network", "/usr/libexec/rk1-data-ready",
              "/usr/libexec/rk1-data", "/usr/sbin/rk1-data-init", "/usr/libexec/rk1-cpuidle"):
        f = files[archive.resolve(files, p)]
        check(f.uid == 0 and f.mode & 0o111, p)
    check(archive.resolve(files, "/sbin/init").endswith("/systemd/systemd"), "PID 1")
    for unit in ("nfs-server.service", "nfs-mountd.service", "proc-fs-nfsd.mount", "ninfod.service", "dhcpcd.service"):
        mask = files["/etc/systemd/system/" + unit]
        check(mask.issym() and mask.linkname == "/dev/null", unit)
    check(not any("ssh_host_" in p or "/authorized_keys" in p or "/.ssh/id_" in p for p in files),
          "unexpected baked keys")
    user = [r.split(":") for r in ext(image, "/etc/shadow").decode().splitlines() if r.startswith("root:")]
    check(len(user) == 1 and user[0][1:3] == [secret.read_text().strip(), "0"] and
          not files["/etc/shadow"].mode & 0o077, "initial password and expiry")
    check(b"common-password" in ext(image, "/etc/pam.d/sshd"), "PAM")
    for unit in ("sysinit.target.wants/rk1-cpuidle.service", "local-fs.target.wants/rk1-data.service",
                 "multi-user.target.wants/rk1-network.service", "getty.target.wants/serial-getty@ttyS2.service",
                 "sockets.target.wants/sshd.socket"):
        path = archive.resolve(files, "/etc/systemd/system/" + unit)
        text = ext(image, path)
        if "serial-getty" in unit:
            check(b"1500000" in text, "console rate")
    table = {r[1]: r for r in (line.split() for line in ext(image, "/etc/fstab").decode().splitlines())
             if r and not r[0].startswith("#")}
    for path, uuid, order in (("/", "3708741d-9c5e-5128-a6ca-2422d04819b7", "1"),
                              ("/data", "58156ea8-1351-5719-b97d-04837aed7899", "2")):
        row = table[path]
        check(row[0] == "PARTUUID=" + uuid and row[2] == "ext4" and row[-2:] == ["0", order], path)
    check("rw" in table["/"][3].split(",") and "noauto" in table["/data"][3].split(","), "mount options")
    info = sp.check_output(["debugfs", "-R", "stat /data", image], stderr=sp.DEVNULL, text=True)
    check(int(re.search(r"Flags: (0x\w+)", info)[1], 16) & 16, "unmounted /data must be immutable")
    for src, dst in [("sshd_config", "/etc/ssh/sshd_config"), ("rk1-network", "/usr/libexec/rk1-network")]:
        check((archive.layer / src).read_bytes() == ext(image, dst), dst)
    check(b"NO_DEEP_SLEEP_CPUS=a76" in ext(image, "/etc/rk1/cpuidle.conf"), "idle policy")
    for unit, line in [("systemd-fsck-root.service", "ExecStart=/usr/libexec/rk1-fsck root"),
                       ("systemd-remount-fs.service", "Requires=systemd-fsck-root.service"),
                       ("data.mount", "Requires=rk1-data.service")]:
        config = ext(image, "/etc/systemd/system/" + unit + ".d/10-rk1.conf")
        check(line.encode() in config, unit)
    base = HERE.parents[1] / "yocto/meta-rk3588-fc/recipes-core/rk1-v5/files"
    check(ext(image, "/usr/sbin/rk1-data-init") == (base / "rk1-data-init").read_bytes(), "rk1-data-init")
    for name in ("rk1-clock", "rk1-data", "rk1-fsck", "rk1-cpuidle", "rk1-data-ready"):
        check(ext(image, "/usr/libexec/" + name) == (base / name).read_bytes(), name)
    check((RELEASE + " ").encode() in ext(image, MODULE), "V5 probe")
    print("PASS systemd, serial, SSH policy, fsck, /data protection, A76, RTBench 1.5.0 and V5 module")


if __name__ == "__main__":
    audit(*map(Path, sys.argv[1:]))
