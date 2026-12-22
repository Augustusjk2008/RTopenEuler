# Private, image-specific provisioning. No local credentials in shared packages.
RK1_V5_DIR := "${@os.path.dirname(bb.utils.which(d.getVar('BBPATH'), 'recipes-core/rk1-v5/files/rk1-data'))}"
RK1_NET_DIR := "${@os.path.dirname(bb.utils.which(d.getVar('BBPATH'), 'recipes-connectivity/rk1-ssh/sshd_config'))}"
RK1_V5_CHECKSUMS = ""
RK1_V5_CHECKSUMS:rk3588-fc:pn-openeuler-image = "${RK1_V5_DIR}:True ${RK1_NET_DIR}:True ${TOPDIR}/conf/rk1-initial.hash:True"
do_rootfs[file-checksums] += "${RK1_V5_CHECKSUMS}"

python rk1_v5_rootfs() {
    import re
    import shutil
    from pathlib import Path
    root = Path(d.getVar("IMAGE_ROOTFS"))
    etc = root / "etc"
    files = Path(d.getVar("RK1_V5_DIR"))
    net = Path(d.getVar("RK1_NET_DIR"))
    units = etc / "systemd/system"
    unitdir = d.getVar("systemd_system_unitdir")
    libexec = root / "usr/libexec"

    def write(dst, text):
        dst.parent.mkdir(parents=True, exist_ok=True)
        if dst.is_symlink():
            dst.unlink()
        dst.write_text(text)
        dst.chmod(0o644)

    def link(path, target):
        path.parent.mkdir(parents=True, exist_ok=True)
        if path.is_symlink():
            path.unlink()
        path.symlink_to(target)

    def dropin(unit, content):
        write(units / (unit + ".d/10-rk1.conf"), content)

    for unit in ("systemd-fsck-root.service", "systemd-remount-fs.service",
                 "sshd.socket", "sshd@.service", "sshdgenkeys.service", "serial-getty@.service"):
        if not (root / unitdir.lstrip("/") / unit).is_file():
            bb.fatal("Missing RK1 systemd unit %s" % unit)
    if not (etc / "pam.d/sshd").is_file() or not (root / "usr/sbin/sshd").is_file():
        bb.fatal("Missing PAM-enabled OpenSSH")
    if list((etc / "ssh").glob("ssh_host_*")) or (root / "root/.ssh/authorized_keys").exists():
        bb.fatal("Unexpected SSH keys in the image")

    # V5.1 resets the inherited controller list before omitting CPU delegation.
    delegate = d.getVar("RK1_V5_ROOT_DELEGATE")
    if delegate:
        template = root / unitdir.lstrip("/") / "user@.service"
        if "Delegate=pids memory cpu" not in template.read_text().splitlines():
            bb.fatal("Unexpected user@.service delegation policy")
        write(units / "user@0.service.d/90-rk1-delegate.conf",
              "[Service]\nDelegate=\nDelegate=" + delegate + "\n")

    # The V5 WKS and Rockchip parameter file share this PARTUUID.
    root_id = "3708741d-9c5e-5128-a6ca-2422d04819b7"
    data_id = "58156ea8-1351-5719-b97d-04837aed7899"
    fstab = etc / "fstab"
    lines = [line for line in fstab.read_text().splitlines() if line.strip() and not line.lstrip().startswith("#")
             and line.split()[1] not in ("/", "/data")]
    write(fstab, "\n".join(lines + [
        "PARTUUID=" + root_id + " / ext4 defaults,rw,errors=remount-ro 0 1",
        "PARTUUID=" + data_id + " /data ext4 noauto,nofail,nodev,nosuid,x-systemd.device-timeout=30s 0 2",
    ]) + "\n")
    dropin("systemd-fsck-root.service", "[Service]\nExecStartPre=/usr/libexec/rk1-clock\n"
           "ExecStart=\nExecStart=/usr/libexec/rk1-fsck root\n"
           "ExecStartPost=/bin/touch /run/rk1-root-checked\n")
    dropin("systemd-remount-fs.service", "[Unit]\nRequires=systemd-fsck-root.service\n"
           "After=systemd-fsck-root.service\nOnFailure=emergency.target\n"
           "[Service]\nExecStartPre=/usr/bin/test -e /run/rk1-root-checked\n")
    guard = "[Unit]\nRequires=rk1-data.service\nAfter=rk1-data.service\n"
    dropin("data.mount", guard + "Wants=rk1-data-ready.service\n")
    device = ("dev-disk-by\\x2dpartuuid-" + data_id.replace("-", "\\x2d"))
    dropin("systemd-fsck@" + device + ".service", guard +
           "[Service]\nExecStart=\nExecStart=/usr/libexec/rk1-fsck data\n")

    libexec.mkdir(parents=True, exist_ok=True)
    for name in ("rk1-clock", "rk1-cpuidle", "rk1-fsck", "rk1-data", "rk1-data-ready", "rk1-network", "rk1-data-init"):
        src = (net if name == "rk1-network" else files) / name
        dst = (root / "usr/sbin" if name == "rk1-data-init" else libexec) / name
        shutil.copyfile(src, dst)
        dst.chmod(0o755)
    write(etc / "rk1/cpuidle.conf", (files / "cpuidle.conf").read_text())
    for unit in files.glob("*.service"):
        write(units / unit.name, unit.read_text())
    for name, target in (("rk1-cpuidle", "sysinit"), ("rk1-data", "local-fs"), ("rk1-network", "multi-user")):
        link(units / (target + ".target.wants") / (name + ".service"), "../" + name + ".service")

    # Keep the serial console independent of disk provisioning and GMAC1.
    link(units / "getty.target.wants/serial-getty@ttyS2.service", unitdir + "/serial-getty@.service")
    link(units / "sockets.target.wants/sshd.socket", unitdir + "/sshd.socket")
    dropin("sshd.socket", "[Socket]\nListenStream=\nListenStream=192.168.137.100:22\nFreeBind=yes\n")
    write(etc / "ssh/sshd_config", (net / "sshd_config").read_text())
    write(etc / "network/interfaces", "auto lo\niface lo inet loopback\n")
    # The RK1 kernel has the NFS client only. Do not start NFS exports or
    # the optional IPv6 node information responder on the debug port.
    # Mask units here because Yocto reapplies package presets after this hook.
    for unit in ("nfs-server.service", "nfs-mountd.service", "proc-fs-nfsd.mount", "ninfod.service",
                 "systemd-networkd.service", "systemd-networkd.socket", "systemd-networkd-wait-online.service",
                 "dhcpcd.service", "dhcpd.service", "dhcpd6.service", "dhcp-server.service",
                 "dhcp-relay.service", "networking.service", "connman.service"):
        link(units / unit, "/dev/null")
    for linkpath in etc.glob("rc*.d/S??dhcp*"):
        if linkpath.is_symlink():
            linkpath.unlink()

    secret = (Path(d.getVar("TOPDIR")) / "conf/rk1-initial.hash").read_text().strip()
    if not re.fullmatch(r"\$6\$[./A-Za-z0-9]+\$[./A-Za-z0-9]{86}", secret):
        bb.fatal("Invalid private password hash")
    shadow = etc / "shadow"
    rows = shadow.read_text().splitlines()
    accounts = [i for i, row in enumerate(rows) if row.startswith("root:")]
    if len(accounts) != 1:
        bb.fatal("Expected a single root account")
    entry = rows[accounts[0]].split(":")
    entry[1:3] = [secret, "0"]
    rows[accounts[0]] = ":".join(entry)
    shadow.write_text("\n".join(rows) + "\n")
    shadow.chmod(0o600)
}
