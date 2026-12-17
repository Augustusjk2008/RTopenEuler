# Opt-in only, included from the isolated V2-B build's conf/rk1-stage.inc.
RK1_V2_FILES := "${@os.path.dirname(bb.utils.which(d.getVar('BBPATH'), 'recipes-kernel/linux/v2/rk1-base-v2.cfg'))}"
FILESEXTRAPATHS:prepend:rk3588-fc:pn-linux-openeuler-rt = "${RK1_V2_FILES}:"
SRC_URI:append:rk3588-fc:pn-linux-openeuler-rt = " file://rk1-base-v2.cfg file://0001-rk1-skip-ivshmem-net.patch"
# kernel-image brings an empty RPM whose postinst creates a dangling Image link.
# Exclude the versioned recommendation from kernel-base as well. The RK1 boot
# image carries the kernel. No kdump service without KEXEC.
RDEPENDS:packagegroup-core-boot:remove:rk3588-fc = "kernel-img kernel-image"
BAD_RECOMMENDATIONS:append:rk3588-fc:pn-openeuler-image = " kdump kernel-image-5.10.0-openeuler"
