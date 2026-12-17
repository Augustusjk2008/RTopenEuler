# Loaded only in the RK1 V3 build. Include the board files and the local hash
# in the image signature so an incremental build cannot reuse a previous login.
RK1_SSH_DIR := "${@os.path.dirname(bb.utils.which(d.getVar('BBPATH'), 'recipes-connectivity/rk1-ssh/sshd_config'))}"
RK1_SSH_CHECKSUMS = ""
RK1_SSH_CHECKSUMS:rk3588-fc:pn-openeuler-image = "${RK1_SSH_DIR}/rk1-network:True ${RK1_SSH_DIR}/sshd_config:True ${TOPDIR}/conf/rk1-initial.hash:True"
do_rootfs[file-checksums] += "${RK1_SSH_CHECKSUMS}"

python rk1_ssh_rootfs() {
    import os
    import re
    from pathlib import Path

    root = Path(d.getVar("IMAGE_ROOTFS"))
    etc = root / "etc"
    src = Path(d.getVar("RK1_SSH_DIR"))
    if not (root / "usr/sbin/sshd").is_file() or not (etc / "pam.d/sshd").is_file():
        bb.fatal("RK1 requires the PAM-enabled OpenSSH server")
    if not (etc / "rc5.d/S09sshd").is_symlink():
        bb.fatal("Missing SSH startup link")
    if list((etc / "ssh").glob("ssh_host_*")) or (root / "root/.ssh/authorized_keys").exists():
        bb.fatal("Unexpected SSH keys in the image")
    (etc / "ssh/sshd_config").write_bytes((src / "sshd_config").read_bytes())

    interfaces = etc / "network/interfaces"
    # Remove the stock eth0, eth1 and example USB network sharing the old IP.
    config, replaced = re.subn(r"(?ms)^# Wired or wireless interfaces\nauto eth0\n"
        r".*?^iface eth1 inet dhcp\n.*?^iface usb0 inet static\n.*?(?=^# Bluetooth networking)",
        "# Only GMAC1 is configured by /etc/init.d/rk1-network.\n\n",
        interfaces.read_text())
    if replaced != 1:
        bb.fatal("Unexpected baseline /etc/network/interfaces")
    interfaces.write_text(config)
    service = etc / "init.d/rk1-network"
    service.write_bytes((src / "rk1-network").read_bytes())
    service.chmod(0o755)
    (etc / "rc5.d/S02rk1-network").symlink_to("../init.d/rk1-network")
    # Do not serve DHCP leases on the host link. Keep the installed package.
    for link in etc.glob("rc*.d/S??dhcp-server"):
        if not link.is_symlink() or os.readlink(link) != "../init.d/dhcp-server":
            bb.fatal("Unexpected DHCP startup file")
        link.unlink()

    secret = (Path(d.getVar("TOPDIR")) / "conf/rk1-initial.hash").read_text().strip()
    if not re.fullmatch(r"\$6\$[./A-Za-z0-9]+\$[./A-Za-z0-9]{86}", secret):
        bb.fatal("Missing or invalid local password hash")
    shadow = etc / "shadow"
    rows = shadow.read_text().splitlines()
    matches = [i for i, row in enumerate(rows) if row.startswith("root:")]
    if len(matches) != 1:
        bb.fatal("Expected a single root account")
    entry = rows[matches[0]].split(":")
    entry[1:3] = [secret, "0"]
    rows[matches[0]] = ":".join(entry)
    shadow.write_text("\n".join(rows) + "\n")
    shadow.chmod(0o600)
}
