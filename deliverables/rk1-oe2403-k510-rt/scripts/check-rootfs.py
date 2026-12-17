#!/usr/bin/env python3
"""Read-only checks of the RK1 rootfs tarball, ext4 filesystem and package manifest."""
import hashlib
from pathlib import Path
import posixpath
import subprocess
import sys
import tarfile


def check(ok, detail):
    if not ok:
        raise SystemExit("FAIL " + detail)


def normalize(name):
    return posixpath.normpath("/" + name.lstrip("/"))


def resolve(files, name):
    # Resolve archive links against the target root, never against the host.
    path = normalize(name)
    for _ in range(40):
        parts = path.split("/")[1:]
        for i in range(len(parts)):
            prefix = "/" + "/".join(parts[:i + 1])
            item = files.get(prefix)
            if item and (item.issym() or item.islnk()):
                base = posixpath.dirname(prefix) if item.issym() else "/"
                path = normalize(posixpath.join(base, item.linkname, *parts[i + 1:]))
                break
        else:
            check(path in files, "missing " + name + " -> " + path)
            return path
    raise SystemExit("FAIL link loop " + name)


def read_ext(image, path):
    data = subprocess.run(["debugfs", "-R", "cat " + path, image],
                          capture_output=True, check=True)
    check(data.stdout, "ext4 " + path)
    return data.stdout


layer = Path(__file__).resolve().parents[1] / "yocto/meta-rk3588-fc/recipes-connectivity/rk1-ssh"


def check_ssh(prefix, image, hash_path):
    def read(path):
        return read_ext(image, path)
    with tarfile.open(prefix + ".tar.gz", "r|gz") as archive:
        files = {normalize(f.name): f for f in archive}
    for path in ("/usr/sbin/sshd", "/usr/bin/ssh-keygen", "/usr/libexec/openssh/sshd_check_keys",
                 "/etc/init.d/sshd", "/etc/init.d/rk1-network"):
        item = files[resolve(files, path)]
        check(item.uid == 0 and item.mode & 0o111, path)
    for name, dest in (("S02rk1-network", "rk1-network"), ("S09sshd", "sshd")):
        link = files["/etc/rc5.d/" + name]
        check(link.issym() and link.linkname == "../init.d/" + dest, name)
    check(not any(path.startswith("/etc/rc") and Path(path).name.startswith("S") and
                  "dhcp" in path for path in files), "DHCP autostart")
    for name, dst in (("sshd_config", "/etc/ssh/sshd_config"),
                      ("rk1-network", "/etc/init.d/rk1-network")):
        check((layer / name).read_bytes() == read(dst), "incorrect " + dst)
    interfaces = read("/etc/network/interfaces").decode()
    auto = [line.strip() for line in interfaces.splitlines() if line.startswith("auto ")]
    check(auto == ["auto lo"] and all(k not in interfaces for k in ("192.168.7.2", "eth0", "eth1")),
          "automatic interface or legacy address")
    print("PASS network and sshd config match layer, auto lo only, no DHCP service startup")
    check(not any("ssh_host_" in p or "/authorized_keys" in p or "/.ssh/id_" in p
                  for p in files), "unexpected keys")
    shadow = files["/etc/shadow"]
    check(shadow.uid == 0 and shadow.mode & 0o077 == 0, "shadow permissions")
    rows = [s.split(":") for s in read("/etc/shadow").decode().splitlines() if s.startswith("root:")]
    check(len(rows) == 1 and rows[0][1] == hash_path.read_text().strip() and
          rows[0][1].startswith("$6$") and rows[0][2] == "0", "root password or expiry")
    check(b"common-password" in read("/etc/pam.d/sshd"), "PAM password handling")
    print("PASS no baked host or client keys, root shadow matches local hash, expired, SSH uses PAM")


if __name__ == "__main__":
    prefix, ext4, local_hash = sys.argv[1:]
    pkgs = {s.split()[0] for s in Path(prefix + ".manifest").read_text().splitlines() if s.strip()}
    check({"openssh-sshd", "openssh-keygen", "iproute2", "rt-tests", "ethtool"} <= pkgs, "base packages")
    check(not {"kernel-vmlinux", "kdump", "dropbear"} & pkgs, "unexpected packages")
    check_ssh(prefix, Path(ext4), Path(local_hash))
