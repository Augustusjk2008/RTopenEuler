# Only the isolated V4 work tree includes this file, after the V2-B fragments.
RK1_V4_FILES := "${@os.path.dirname(bb.utils.which(d.getVar('BBPATH'), 'recipes-kernel/linux/v4/rk1-v4.cfg'))}"
FILESEXTRAPATHS:prepend:rk3588-fc:pn-linux-openeuler-rt = "${RK1_V4_FILES}:"
SRC_URI:append:rk3588-fc:pn-linux-openeuler-rt = " file://rk1-v4.cfg file://rk1-v4-opp.dtsi"
BAD_RECOMMENDATIONS:append:rk3588-fc:pn-openeuler-image = " kernel-image-5.10.0-openeuler-rk1-v4"

# kernel-yocto appends linux-openeuler.inc's suffix after merging the fragments.
do_kernel_configme:append:rk3588-fc:pn-linux-openeuler-rt() {
    grep -Fxq 'CONFIG_LOCALVERSION="-openeuler-rk1-v4"' ${B}/.config || bbfatal "V4 fragment missing"
    sed -i '/^CONFIG_LOCALVERSION="-openeuler"$/d' ${B}/.config
}

do_configure:append:rk3588-fc:pn-linux-openeuler-rt() {
    for opt in 'CONFIG_LOCALVERSION="-openeuler-rk1-v4"' '# CONFIG_SCHED_DEBUG is not set' \
        '# CONFIG_SCHEDSTATS is not set' '# CONFIG_DEBUG_CREDENTIALS is not set' \
        '# CONFIG_DEBUG_DEVRES is not set' CONFIG_DEBUG_INFO=y CONFIG_EVENT_TRACING=y CONFIG_FTRACE=y; do
        grep -Fxq "$opt" ${B}/.config || bbfatal "RK1 V4 missing $opt"
    done
    cat ${WORKDIR}/rk3588-rk2603-rk1-linux.dts ${WORKDIR}/rk1-v4-opp.dtsi > ${S}/arch/arm64/boot/dts/rockchip/rk3588-rk2603-rk1-linux.dts
}
