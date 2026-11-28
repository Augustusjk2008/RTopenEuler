#!/usr/bin/env bash
# Source this file in a Linux Bash shell to select this SDK.
if [[ "${BASH_SOURCE[0]}" == "$0" ]]; then
    echo 'Run: source /path/to/rk1-sdk/environment-setup.sh' >&2
    exit 2
fi
RK1_SDK_ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd -P) || return 1
export RK1_SDK_ROOT
export RK1_SYSROOT="$RK1_SDK_ROOT/sysroot"
export CROSS_COMPILE=aarch64-openeuler-linux-gnu-
export PATH="$RK1_SDK_ROOT/toolchain/bin:$PATH"
export CC="${CROSS_COMPILE}gcc" CXX="${CROSS_COMPILE}g++"
export AR="${CROSS_COMPILE}ar" RANLIB="${CROSS_COMPILE}ranlib" STRIP="${CROSS_COMPILE}strip" READELF="${CROSS_COMPILE}readelf"
export PKG_CONFIG_SYSROOT_DIR="$RK1_SYSROOT"
export PKG_CONFIG_LIBDIR="$RK1_SYSROOT/usr/lib64/pkgconfig:$RK1_SYSROOT/usr/lib/pkgconfig:$RK1_SYSROOT/usr/share/pkgconfig"
unset PKG_CONFIG_PATH
