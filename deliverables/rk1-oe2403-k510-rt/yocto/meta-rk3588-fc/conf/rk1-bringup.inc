# Optional first RK1 rootfs. In local.conf select this OR rk1-bench.inc.
# The BSP appends ext4 and wic. Keep the rootfs, skip the generic disk layout.
IMAGE_FSTYPES:remove:rk3588-fc:pn-openeuler-image = "wic"
IMAGE_FEATURES:remove:rk3588-fc:pn-openeuler-image = "allow-empty-password allow-root-login ssh-server-openssh"
# packagegroup-preempt-rt already selects rt-tests, hwlatdetect, stress-ng and screen.
# Provision an approved maintenance account separately before using the image.
IMAGE_INSTALL:append:rk3588-fc:pn-openeuler-image = " iproute2 ethtool"
# The 24.03 RPMs omit these runtime dependencies. cyclictest, oslat and
# signaltest need libnuma. Keep the inherited base utilities runnable as well.
IMAGE_INSTALL:append:rk3588-fc:pn-openeuler-image = " numactl lzo lz4 libpcre mpfr libaio popt"
