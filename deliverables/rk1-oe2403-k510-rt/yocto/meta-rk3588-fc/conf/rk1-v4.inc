# V4 extends the independent V3 SSH configuration. No IRQ or network tuning.
FILESEXTRAPATHS:prepend:pn-can-utils = "${TOPDIR}/v4-sources:"
FILESEXTRAPATHS:prepend:pn-i2c-tools = "${TOPDIR}/v4-sources:"
COMPATIBLE_MACHINE:rk3588-fc:pn-rk1-rtbench = "^rk3588-fc$"
IMAGE_INSTALL:append:rk3588-fc:pn-openeuler-image = " can-utils i2c-tools libgpiod-tools spidev-test rk1-rtbench"
