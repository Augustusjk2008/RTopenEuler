# Only the isolated V5 work tree includes this file, after the V2-B fragments.
RK1_V5_FILES := "${@os.path.dirname(bb.utils.which(d.getVar('BBPATH'), 'recipes-kernel/linux/v5/rk1-v5.cfg'))}"
FILESEXTRAPATHS:prepend:rk3588-fc:pn-linux-openeuler-rt = "${RK1_V5_FILES}:${RK1_V5_FILES}/../v4:"
SRC_URI:append:rk3588-fc:pn-linux-openeuler-rt = " file://0010-rk1-rt-ktimers-oe2403.patch file://rk1-v5.cfg file://rk1-v4-opp.dtsi"
BAD_RECOMMENDATIONS:append:rk3588-fc:pn-openeuler-image = " kernel-image-5.10.0-openeuler-rk1-v5"

# kernel-yocto appends linux-openeuler.inc's suffix after merging the fragments.
do_kernel_configme:append:rk3588-fc:pn-linux-openeuler-rt() {
    grep -Fxq 'CONFIG_LOCALVERSION="-openeuler-rk1-v5"' ${B}/.config || bbfatal "V5 fragment missing"
    sed -i '/^CONFIG_LOCALVERSION="-openeuler"$/d' ${B}/.config
}

do_configure:append:rk3588-fc:pn-linux-openeuler-rt() {
    for opt in 'CONFIG_LOCALVERSION="-openeuler-rk1-v5"' '# CONFIG_SCHED_DEBUG is not set' \
        '# CONFIG_SCHEDSTATS is not set' '# CONFIG_DEBUG_CREDENTIALS is not set' \
        '# CONFIG_DEBUG_DEVRES is not set' '# CONFIG_MEMCG is not set' CONFIG_CGROUPS=y CONFIG_CGROUP_PIDS=y CONFIG_AUTOFS_FS=y CONFIG_MS5637=y CONFIG_DEBUG_INFO=y CONFIG_EVENT_TRACING=y CONFIG_FTRACE=y; do
        grep -Fxq "$opt" ${B}/.config || bbfatal "RK1 V5 missing $opt"
    done
    grep -Fq '"ktimers/%u"' ${S}/kernel/softirq.c || bbfatal "Missing ktimers"
    cat ${WORKDIR}/rk3588-rk2603-rk1-linux.dts ${WORKDIR}/rk1-v4-opp.dtsi > ${S}/arch/arm64/boot/dts/rockchip/rk3588-rk2603-rk1-linux.dts
}
