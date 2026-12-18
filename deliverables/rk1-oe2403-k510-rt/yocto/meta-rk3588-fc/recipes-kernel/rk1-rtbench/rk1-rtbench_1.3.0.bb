SUMMARY = "RK1 RTBench userspace runner and matching optional timer module"
HOMEPAGE = "https://github.com/Augustusjk2008/RTopenEuler"
LICENSE = "GPL-2.0-only"
LIC_FILES_CHKSUM = "file://rtbench.cpp;beginline=1;endline=1;md5=50d2ba0afecd20f74c12a4bdbcfcfe61"

# Enabled only from conf/rk1-v4.inc. prepare-sources.sh pins the upstream
# revision and verifies hashes before the disconnected build.
COMPATIBLE_MACHINE = "^$"
FILESEXTRAPATHS:prepend = "${TOPDIR}/v4-sources:"
SRC_URI = "file://rtbench.cpp;subdir=board \
           file://rtbench_abi.h;subdir=board \
           file://rk1_rtbench.c;subdir=board/kmod \
           file://Makefile;subdir=board/kmod"
S = "${WORKDIR}/board"

inherit module

do_compile() {
    ${CXX} ${CPPFLAGS} ${CXXFLAGS} -std=c++17 -pthread -Wall -Wextra \
        ${S}/rtbench.cpp ${LDFLAGS} -Wl,-z,now -o ${B}/rk1-rtbench
    unset CFLAGS CPPFLAGS CXXFLAGS LDFLAGS
    oe_runmake -C ${STAGING_KERNEL_DIR} O=${STAGING_KERNEL_BUILDDIR} M=${S}/kmod \
        CC="${KERNEL_CC}" LD="${KERNEL_LD}" AR="${KERNEL_AR}" modules
}

# Keep the module load-on-demand. No IRQ tuning or benchmark is run at boot.
do_install() {
    # Desktop 1.3.0 checks for /data before it uploads anything. No repartitioning.
    install -d -m0700 ${D}/data
    install -Dm0755 ${B}/rk1-rtbench ${D}${bindir}/rk1-rtbench
    install -Dm0644 ${S}/kmod/rk1_rtbench.ko \
        ${D}${nonarch_base_libdir}/modules/${KERNEL_VERSION}/extra/rk1_rtbench.ko
}

FILES:${PN} += "${bindir}/rk1-rtbench /data"
