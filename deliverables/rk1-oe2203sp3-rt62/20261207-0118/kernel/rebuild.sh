#!/usr/bin/env bash
# Run from the project root. Argument is a new, empty directory.
set -eo pipefail
repo=$(pwd -P)
self=$(cd "$(dirname "$0")" && pwd -P)
target=$(realpath -m "${1:?specify a fresh empty work directory}")
if [[ -e "$target" && -n "$(ls -A "$target")" ]]; then
    echo "Build directory must be empty: $target" >&2
    exit 1
fi
mkdir -p "$target"
source "${EVB7_TOOLS_ENV:-$HOME/.local/evb7-tools/env.sh}"
set -u
src=$target/src
out=$target/out
modules=$target/modules
export ARCH=arm64 LOCALVERSION= KBUILD_BUILD_USER=rk1 KBUILD_BUILD_HOST=builder
# Reproduce the two wall-clock strings found in this release of the legacy
# Mali driver. GCC formats SOURCE_DATE_EPOCH as UTC for __DATE__/__TIME__.
export SOURCE_DATE_EPOCH=1795835231
export MALI_BUILD_DATE='Sat Nov 28 02:54:12 AM NZDT 2026'
export KBUILD_BUILD_TIMESTAMP='2026-12-06 09:54:00 UTC' KBUILD_BUILD_VERSION=1
export CROSS_COMPILE="${CROSS_COMPILE:-$repo/openeuler-sbc-sig/scripts/build/openeuler_gcc_arm64le/bin/aarch64-openeuler-linux-gnu-}"
export KCFLAGS="-ffile-prefix-map=$repo/=workspace/ -ffile-prefix-map=$out/=build/ -ffile-prefix-map=$src/=source/"
base=2d3fca5f358ac25dcb6a951d551e0d7625ae76f8
git -C "$repo/openEuler-RK3588-kernel" worktree add --detach "$src" "$base"
for patch in "$self"/patches/*.patch; do
    git -C "$src" apply --whitespace=nowarn "$patch"
done
kmake() { make -C "$src" O="$out" "$@"; }
mkdir -p "$out" "$modules"
kmake openeuler_rk3588_defconfig
(cd "$src" && scripts/kconfig/merge_config.sh -m -O "$out" "$out/.config" "$self/rt.fragment")
kmake olddefconfig
kmake prepare
release=$(kmake -s --no-print-directory kernelrelease)
test "$release" = "$(cat "$self/KERNELRELEASE")"
grep -qx 'CONFIG_PREEMPT_RT=y' "$out/.config"
grep -qx '# CONFIG_RAID6_PQ_BENCHMARK is not set' "$out/.config"
grep -qx '# CONFIG_WIREGUARD_DEBUG is not set' "$out/.config"
grep -qx '# CONFIG_CPU_FREQ_TIMES is not set' "$out/.config"
kmake -j"${JOBS:-8}" Image modules rockchip/rk3588-evb7-openEuler.dtb
kmake INSTALL_MOD_PATH="$modules" INSTALL_MOD_STRIP=1 modules_install
for link in "$modules/lib/modules/$release/build" "$modules/lib/modules/$release/source"; do
    if [[ -L $link ]]; then unlink "$link"; fi
done
depmod -b "$modules" -F "$out/System.map" "$release"
kmake savedefconfig
