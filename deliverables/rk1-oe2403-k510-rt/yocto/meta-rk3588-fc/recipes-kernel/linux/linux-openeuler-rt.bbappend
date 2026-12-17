# Mount the board directory read-only, keeping the relative layout intact.
FILESEXTRAPATHS:prepend:rk3588-fc := "${THISDIR}/../../../../devicetree/working:${THISDIR}/../../../../kernel/config-fragments:"
COMPATIBLE_MACHINE:append:rk3588-fc = "|rk3588-fc"

# Bench candidate. Set RK1_RT_TUNING = "" for the original RK1 diagnostic kernel.
RK1_RT_TUNING ??= "hz1000 performance no-debug-preempt no-debug-spinlock vendor-sched"

def rk1_rt_fragments(d):
    options = d.getVar("RK1_RT_TUNING").split()
    allowed = {"hz1000", "performance", "no-debug-preempt", "no-debug-spinlock", "vendor-sched"}
    unknown = set(options) - allowed
    if unknown:
        bb.fatal("Unknown RK1_RT_TUNING: %s" % " ".join(sorted(unknown)))
    return " ".join("rk1-%s.cfg" % opt for opt in dict.fromkeys(options))

RK1_RT_FRAGMENTS:rk3588-fc = "${@rk1_rt_fragments(d)}"
SRC_URI:append:rk3588-fc = " file://rk3588-rk2603-rk1-linux.dts file://rk3588-fc.cfg ${@' '.join('file://' + f for f in d.getVar('RK1_RT_FRAGMENTS').split())}"

do_configure:prepend:rk3588-fc() {
    install -m 0644 ${WORKDIR}/rk3588-rk2603-rk1-linux.dts ${S}/arch/arm64/boot/dts/rockchip/
}

do_configure:append:rk3588-fc() {
    for opt in CONFIG_PREEMPT_RT=y CONFIG_HIGH_RES_TIMERS=y CONFIG_IRQ_FORCED_THREADING=y \
               CONFIG_RT_MUTEXES=y CONFIG_RCU_BOOST=y CONFIG_NO_HZ_IDLE=y \
               CONFIG_WATCHDOG=y CONFIG_CPU_FREQ_THERMAL=y CONFIG_CPU_FREQ_GOV_SCHEDUTIL=y; do
        grep -Fxq "$opt" ${B}/.config || bbfatal "RK1 missing $opt"
    done
    for fragment in rk3588-fc.cfg ${RK1_RT_FRAGMENTS}; do
        while read -r opt; do
            case "$opt" in
                CONFIG_*=*|"# CONFIG_"*" is not set")
                    grep -Fxq "$opt" ${B}/.config || bbfatal "RK1 $fragment mismatch $opt" ;;
            esac
        done < "${WORKDIR}/$fragment"
    done
}
