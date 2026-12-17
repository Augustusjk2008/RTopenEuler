# Opt-in V3. The V2 machine, kernel, root layout and RT settings remain in use.
INHERIT += "rk1-ssh"
IMAGE_INSTALL:append:rk3588-fc:pn-openeuler-image = " openssh-sshd openssh-keygen"
# Replace the distribution's empty initial password + expiry with the hashed
# password and mandatory change in rk1_ssh_rootfs.
EXTRA_USERS_PARAMS:rk3588-fc:pn-openeuler-image = ""
ROOTFS_POSTPROCESS_COMMAND:append:rk3588-fc:pn-openeuler-image = " rk1_ssh_rootfs; "
