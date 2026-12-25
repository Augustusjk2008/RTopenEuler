#!/bin/bash
# run.sh NAME CONFIG JOBS: compile the whole kernel once more, outside the batch, with GCC's dataflow warnings on.
# NAME is o2 or os; the objects go to NAME.out and are thrown away, only NAME.log and NAME.warn stay.
set -e
cd "$(dirname "$(realpath "$0")")"; R=$PWD/../../..; SRC=$(realpath $R/tmp/rk1-20261225-2000/kernel-build/src)
source "${EVB7_TOOLS_ENV:-$HOME/.local/evb7-tools/env.sh}"
CC64=$(realpath $R)/openeuler-sbc-sig/scripts/build/openeuler_gcc_arm64le/bin/aarch64-openeuler-linux-gnu-
W="-Wmaybe-uninitialized -Wuninitialized -Warray-bounds -Wstringop-overflow -Wstringop-overread -Wrestrict -Wreturn-local-addr -Wzero-length-bounds -Wnull-dereference -Wshift-overflow=2 -Wdiv-by-zero -Waggressive-loop-optimizations"
mkdir -p $1.out; cp "$2" $1.out/.config
m() { make -C "$SRC" O="$PWD/$1.out" ARCH=arm64 CROSS_COMPILE="$CC64" "${@:2}"; }
m $1 olddefconfig > $1.log 2>&1
cmp <(grep -v '^#' "$2") <(grep -v '^#' $1.out/.config)
m $1 -k -j$3 KCFLAGS="$W" Image modules >> $1.log 2>&1 && echo "$1 built" || echo "$1 failed"
grep "warning:" $1.log | sed -E 's|^.*kernel-build/src/||; s|^\.\./||; s/:[0-9]+:[0-9]+:/:/' | sort | uniq -c > $1.warn; wc -l $1.warn
