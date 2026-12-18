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
export KBUILD_BUILD_TIMESTAMP='2026-12-18 03:35:00 UTC' KBUILD_BUILD_VERSION=1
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
# Kernel debugging off (rt.fragment); some of these disappear from .config entirely.
for opt in DEBUG_PREEMPT DEBUG_SPINLOCK DEBUG_CREDENTIALS DEBUG_DEVRES DEBUG_MISC SCHED_DEBUG SCHEDSTATS \
           SCHED_INFO TASK_DELAY_ACCT SLUB_DEBUG RCU_TRACE PM_DEBUG REGULATOR_DEBUG MMC_TEST DMABUF_DEBUG \
           SW_SYNC_DEBUG USB_GADGET_DEBUG_FILES CIFS_DEBUG LOCKDEP DEBUG_LOCK_ALLOC DEBUG_ATOMIC_SLEEP; do
    if grep -q "^CONFIG_$opt=" "$out/.config"; then echo "CONFIG_$opt is still set" >&2; exit 1; fi
done
# Diagnosis kept: ftrace tracepoints (needed by RTBench's kernel module), perf, debugfs.
for opt in FTRACE EVENT_TRACING TRACEPOINTS PERF_EVENTS DEBUG_FS; do
    grep -qx "CONFIG_$opt=y" "$out/.config"
done
kmake -j"${JOBS:-8}" Image modules rockchip/rk3588-evb7-openEuler.dtb
# DDR at one fixed frequency (patch 0008): no system-status-level, auto-freq-en = <0>.
dmc=$("$out/scripts/dtc/dtc" -q -I dtb -O dts "$out/arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dtb" |
      awk '/^\tdmc \{/,/^\t\};/')
grep -q 'auto-freq-en = <0x00>;' <<<"$dmc"
if grep -q 'system-status-level' <<<"$dmc"; then echo "dmc still has system-status-level" >&2; exit 1; fi
# Timer softirqs in the per-CPU ktimers threads (patch 0010).
grep -aq 'ktimers/%u' "$out/arch/arm64/boot/Image"
kmake INSTALL_MOD_PATH="$modules" INSTALL_MOD_STRIP=1 modules_install
for link in "$modules/lib/modules/$release/build" "$modules/lib/modules/$release/source"; do
    if [[ -L $link ]]; then unlink "$link"; fi
done
depmod -b "$modules" -F "$out/System.map" "$release"
kmake savedefconfig
