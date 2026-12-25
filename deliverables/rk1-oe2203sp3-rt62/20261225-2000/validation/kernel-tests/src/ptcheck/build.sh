#!/bin/bash
# build.sh: ptcheck.ko for the old and the new kernel
cd "$(dirname "$(realpath "$0")")"; R=$(realpath ../../..); source "$HOME/.local/evb7-tools/env.sh"; X=$R/openeuler-sbc-sig/scripts/build/openeuler_gcc_arm64le/bin/aarch64-openeuler-linux-gnu-
for b in 20261222-0355 20261225-2000; do rm -rf b.$b; cp -r mod b.$b; make -s -C $R/tmp/rk1-$b/kernel-build/src O=$R/tmp/rk1-$b/kernel-build/out M=$PWD/b.$b ARCH=arm64 CROSS_COMPILE=$X modules 2>&1 | grep -v "^make" ; mkdir -p vm; cp b.$b/ptcheck.ko vm/ptcheck-$b.ko; done; ls -la vm
