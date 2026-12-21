#!/usr/bin/env bash
# Run from the project root. Argument is a new, empty directory.
#
# Tuning options (A/B tests): RK1_TUNING="o2 jump-label" adds tuning/<name>.cfg
# after rt.fragment. Default: the names in TUNING (empty = the delivered kernel).
# A non-empty selection changes uname -v to "#1+<names> ...", so RTBench and
# external modules built for another selection are never matched to it.
set -eo pipefail
repo=$(pwd -P)
self=$(cd "$(dirname "$0")" && pwd -P)
target=$(realpath -m "${1:?specify a fresh empty work directory}")
tuning=()
for name in ${RK1_TUNING-$(grep -v '^#' "$self/TUNING")}; do
    if [[ ! $name =~ ^[a-z0-9-]+$ || ! -f $self/tuning/$name.cfg ]]; then
        echo "Unknown tuning option '$name'. Available: $(cd "$self/tuning" && ls *.cfg | sed 's/\.cfg$//' | xargs)" >&2
        exit 1
    fi
    for seen in "${tuning[@]}"; do
        if [[ $seen == "$name" ]]; then echo "Tuning option '$name' given twice" >&2; exit 1; fi
    done
    tuning+=("$name")
done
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
if (( ${#tuning[@]} )); then
    KBUILD_BUILD_VERSION=1+$(IFS=+; echo "${tuning[*]}")
fi
# uname -v is cut at 64 characters; a cut would hide the tuning names.
uts="#$KBUILD_BUILD_VERSION SMP PREEMPT_RT $KBUILD_BUILD_TIMESTAMP"
if (( ${#uts} > 64 )); then echo "uname -v too long: $uts" >&2; exit 1; fi
echo "Tuning: ${tuning[*]:-none}  uname -v: $uts"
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
fragments=("$self/rt.fragment")
for name in "${tuning[@]}"; do fragments+=("$self/tuning/$name.cfg"); done
(cd "$src" && scripts/kconfig/merge_config.sh -m -O "$out" "$out/.config" "${fragments[@]}")
kmake olddefconfig
# Every line of every fragment must hold in the final .config (a later fragment
# overrides an earlier one). "is not set" also holds when Kconfig dropped the
# symbol because its dependencies are off.
declare -A want=()
for fragment in "${fragments[@]}"; do
    while IFS= read -r line; do
        if [[ $line =~ ^(CONFIG_[A-Za-z0-9_]+)=(.*)$ ]]; then
            want[${BASH_REMATCH[1]}]=${BASH_REMATCH[2]}
        elif [[ $line =~ ^\#\ (CONFIG_[A-Za-z0-9_]+)\ is\ not\ set$ ]]; then
            want[${BASH_REMATCH[1]}]=n
        fi
    done < "$fragment"
done
for opt in "${!want[@]}"; do
    if [[ ${want[$opt]} == n ]]; then
        if grep -q "^$opt=" "$out/.config"; then echo "$opt is set, the fragments want it off" >&2; exit 1; fi
    elif ! grep -Fxq "$opt=${want[$opt]}" "$out/.config"; then
        echo "$opt is not ${want[$opt]} in the final .config" >&2; exit 1
    fi
done
echo "Fragments hold: ${#want[@]} options from ${#fragments[@]} file(s)"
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
