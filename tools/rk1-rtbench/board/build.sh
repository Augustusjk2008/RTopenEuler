#!/usr/bin/env bash
# Build the board-side files of the RK1 real-time bench on an x86-64 Linux host.
#   bash build.sh SDK_DIR KERNEL_SRC KERNEL_OUT [KERNEL_SRC KERNEL_OUT ...] [OUTPUT_DIR]
# SDK_DIR is the unpacked RK1 SDK (environment-setup.sh); each KERNEL_SRC/KERNEL_OUT pair is the
# source and output tree of a kernel the boards run: the kernel module is built once per kernel
# and the desktop loads the one built for the board's exact kernel (uname -r and uname -v).
# OUTPUT_DIR defaults to ../desktop/board-bundle, which the desktop uploads to /data on the board.
set -euo pipefail
usage="usage: bash build.sh SDK_DIR KERNEL_SRC KERNEL_OUT [KERNEL_SRC KERNEL_OUT ...] [OUTPUT_DIR]"
[[ $# -ge 3 ]] || { echo "$usage" >&2; exit 2; }
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
sdk=$(realpath "$1"); shift
out=$here/../desktop/board-bundle
if (( $# % 2 )); then out=${*: -1}; set -- "${@:1:$#-1}"; fi
out=$(realpath -m "$out")
(( $# >= 2 )) || { echo "$usage" >&2; exit 2; }
source "$sdk/environment-setup.sh"
[[ $("$CC" -dumpmachine) == aarch64-openeuler-linux-gnu ]]
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cp -r "$here"/rtbench_abi.h "$here"/rtbench.cpp "$work/"
# -z now: resolve every symbol at load time, so no lazy binding runs inside the real-time threads.
"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pthread -Wl,-z,now -Wl,-z,relro "$work/rtbench.cpp" -o "$work/rk1-rtbench"
"$READELF" -dW "$work/rk1-rtbench" | grep -E "FLAGS.*NOW|BIND_NOW" >/dev/null
"$STRIP" "$work/rk1-rtbench"
"$READELF" -lW "$work/rk1-rtbench" | grep -F '/lib/ld-linux-aarch64.so.1' >/dev/null
glibcxx=$("$READELF" -V "$work/rk1-rtbench" | grep -o 'GLIBCXX_[0-9.]*' | sort -uV | tail -1)
# The board's libstdc++ (SP3, GCC 10.3) provides up to GLIBCXX_3.4.28.
[[ $(printf '%s\nGLIBCXX_3.4.28\n' "$glibcxx" | sort -V | tail -1) == GLIBCXX_3.4.28 ]]
# One module per kernel, named after the kernel's build time (rk1_rtbench-YYYYMMDD-HHMM.ko);
# the module itself is always called rk1_rtbench.
kernels=$work/kernels.tsv
: > "$kernels"
while (( $# )); do
    ksrc=$(realpath "$1"); kout=$(realpath "$2"); shift 2
    release=$(cat "$kout/include/config/kernel.release")
    uts=$(sed -n 's/^#define UTS_VERSION "\(.*\)"$/\1/p' "$kout/include/generated/compile.h")
    [[ -n $uts && -n $release ]]
    stamp=$(sed -n 's/.* \([0-9]\{4\}\)-\([0-9][0-9]\)-\([0-9][0-9]\) \([0-9][0-9]\):\([0-9][0-9]\):[0-9][0-9] .*/\1\2\3-\4\5/p' <<<"$uts")
    [[ -n $stamp ]] || stamp=$(printf %s "$uts" | sha256sum | cut -c1-8)
    # Kernels built with tuning options (rebuild.sh RK1_TUNING) have "#1+o2+jump-label ..." in uname -v.
    tuning=$(sed -n 's/^#[0-9]*+\([a-z0-9+-]*\) .*/\1/p' <<<"$uts" | tr + -)
    name=rk1_rtbench-$stamp${tuning:+-$tuning}.ko
    ! grep -q "^$name	" "$kernels" || { echo "two kernels give the module name $name" >&2; exit 1; }
    rm -rf "$work/kmod" && cp -r "$here/kmod" "$work/kmod"
    make -s -C "$ksrc" O="$kout" M="$work/kmod" ARCH=arm64 CROSS_COMPILE="$CROSS_COMPILE" modules
    "$STRIP" --strip-debug "$work/kmod/rk1_rtbench.ko"
    vermagic=$(modinfo -F vermagic "$work/kmod/rk1_rtbench.ko" | sed 's/ *$//')
    [[ $vermagic == "$release SMP preempt_rt mod_unload aarch64" ]]
    [[ $(modinfo -F name "$work/kmod/rk1_rtbench.ko") == rk1_rtbench ]]
    mv "$work/kmod/rk1_rtbench.ko" "$work/$name"
    printf '%s\t%s\t%s\t%s\n' "$name" "$release" "$uts" "$vermagic" >> "$kernels"
done
mkdir -p "$out"
rm -f -- "$out"/rk1_rtbench*.ko "$out/manifest.json"
install -m 0755 "$work/rk1-rtbench" "$out/rk1-rtbench"
cut -f1 "$kernels" | while read -r name; do install -m 0644 "$work/$name" "$out/$name"; done
version=$(sed -n 's/^#define TOOL_VERSION "\(.*\)"$/\1/p' "$here/rtbench.cpp")
abi=$(sed -n 's/^#define RTB_ABI_VERSION \([0-9]*\)$/\1/p' "$here/rtbench_abi.h")
python3 - "$out" "$version" "$abi" "$kernels" "$("$CXX" -dumpfullversion)" "$(basename "$sdk")" "$glibcxx" <<'PY'
import hashlib, json, sys, datetime
from pathlib import Path
out = Path(sys.argv[1])
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
modules = [dict(zip(("file", "kernel_release", "kernel_uts_version", "vermagic"), line.split("\t")))
           for line in Path(sys.argv[4]).read_text().splitlines()]
manifest = dict(tool="rk1-rtbench", tool_version=sys.argv[2], abi=int(sys.argv[3]), modules=modules, gcc=sys.argv[5], sdk=sys.argv[6],
                max_glibcxx=sys.argv[7], built_utc=datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
                files={n: sha(out / n) for n in ["rk1-rtbench"] + [m["file"] for m in modules]})
(out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
print(json.dumps(manifest, indent=2))
PY
