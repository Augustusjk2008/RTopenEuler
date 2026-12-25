#!/bin/bash
# build.sh: cross-build the kernel's own self-tests (tools/testing/selftests) with the RK1 SDK, into install/
cd "$(dirname "$(realpath "$0")")"; R=$(realpath ../../..); set -e
source $R/tmp/rk1-sdk2-extract.29bm/rk1-sdk-20261128-0245-linux-x86_64/environment-setup.sh > /dev/null
make -s -C src ARCH=arm64 headers_install INSTALL_HDR_PATH=$PWD/src/usr > hdr.log 2>&1 || { tail -5 hdr.log; exit 1; }
T="arm64 breakpoints capabilities clone3 core exec filesystems futex ipc kcmp membarrier mincore mqueue openat2 pidfd prctl proc ptrace rseq seccomp sigaltstack splice sync timens timers tmpfs vDSO vm cgroup clone3 net"
rm -rf install; mkdir install
make -k -j4 -C src/tools/testing/selftests ARCH=arm64 CROSS_COMPILE=$CROSS_COMPILE CC="$CC" TARGETS="$T" KSFT_KHDR_INSTALL=0 INSTALL_PATH=$PWD/install install > build.log 2>&1 || true
grep -E "error:|\*\*\*" build.log | sort | uniq -c | sort -rn | head -20
find install -type f | wc -l; ls install
