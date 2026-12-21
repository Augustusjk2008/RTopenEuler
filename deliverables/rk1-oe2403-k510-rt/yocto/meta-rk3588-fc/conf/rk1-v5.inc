# V5 uses the same performance and peripheral choices as V4.
INIT_MANAGER = "systemd"
require conf/rk1-v5-kernel.inc
require conf/rk1-v4.inc
PREFERRED_VERSION_rk1-rtbench = "1.5.0"
IMAGE_INSTALL:append:rk3588-fc:pn-openeuler-image = " openssh-sshd openssh-keygen util-linux-fsck e2fsprogs-e2fsck e2fsprogs-mke2fs util-linux-findmnt util-linux-blkid util-linux-sfdisk util-linux-blockdev"
EXTRA_USERS_PARAMS:rk3588-fc:pn-openeuler-image = ""
FILESEXTRAPATHS:append = "/home/openeuler/extra/${BPN}:"
INHERIT += "rk1-v5"
ROOTFS_POSTPROCESS_COMMAND:append:rk3588-fc:pn-openeuler-image = " rk1_v5_rootfs; "
IMAGE_INSTALL:append:rk3588-fc:pn-openeuler-image = " bash coreutils diffutils util-linux-partx util-linux-lsblk util-linux-flock"
