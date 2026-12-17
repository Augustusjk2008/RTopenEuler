# Include after rk1-bringup.inc only for the isolated V2 build.
# Keep the package removals literal so the two packagegroup signatures differ.
RDEPENDS:packagegroup-core-boot:remove:rk3588-fc = "kernel-vmlinux"
# The disposable SDK's Python caches change inodes across Docker runs.
# Target files under the recipe work directory remain subject to pseudo.
PSEUDO_IGNORE_PATHS:append:pn-openeuler-image = ",${OPENEULER_NATIVESDK_SYSROOT}/usr/lib/python3.11/"
