#!/usr/bin/env bash
# Build the board-side files of the RK1 real-time bench on an x86-64 Linux host.
#   bash build.sh SDK_DIR KERNEL_SRC KERNEL_OUT [OUTPUT_DIR]
# SDK_DIR is the unpacked RK1 SDK (environment-setup.sh); KERNEL_SRC/KERNEL_OUT are the
# source and output trees of the kernel the board runs. OUTPUT_DIR defaults to
# ../desktop/board-bundle, which the desktop application uploads to /data on the board.
set -euo pipefail
[[ $# == 3 || $# == 4 ]] || { echo "usage: bash build.sh SDK_DIR KERNEL_SRC KERNEL_OUT [OUTPUT_DIR]" >&2; exit 2; }
here=$(cd -- "$(dirname -- "$0")" && pwd -P)
sdk=$(realpath "$1"); ksrc=$(realpath "$2"); kout=$(realpath "$3")
out=$(realpath -m "${4:-$here/../desktop/board-bundle}")
source "$sdk/environment-setup.sh"
[[ $("$CC" -dumpmachine) == aarch64-openeuler-linux-gnu ]]
release=$(cat "$kout/include/config/kernel.release")
uts=$(sed -n 's/^#define UTS_VERSION "\(.*\)"$/\1/p' "$kout/include/generated/compile.h")
[[ -n $uts && -n $release ]]
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
cp -r "$here"/rtbench_abi.h "$here"/rtbench.cpp "$here"/kmod "$work/"
# -z now: resolve every symbol at load time, so no lazy binding runs inside the real-time threads.
"$CXX" -std=c++17 -O2 -Wall -Wextra -Werror -pthread -Wl,-z,now -Wl,-z,relro "$work/rtbench.cpp" -o "$work/rk1-rtbench"
"$READELF" -dW "$work/rk1-rtbench" | grep -E "FLAGS.*NOW|BIND_NOW" >/dev/null
"$STRIP" "$work/rk1-rtbench"
"$READELF" -lW "$work/rk1-rtbench" | grep -F '/lib/ld-linux-aarch64.so.1' >/dev/null
glibcxx=$("$READELF" -V "$work/rk1-rtbench" | grep -o 'GLIBCXX_[0-9.]*' | sort -uV | tail -1)
# The board's libstdc++ (SP3, GCC 10.3) provides up to GLIBCXX_3.4.28.
[[ $(printf '%s\nGLIBCXX_3.4.28\n' "$glibcxx" | sort -V | tail -1) == GLIBCXX_3.4.28 ]]
make -s -C "$ksrc" O="$kout" M="$work/kmod" ARCH=arm64 CROSS_COMPILE="$CROSS_COMPILE" modules
"$STRIP" --strip-debug "$work/kmod/rk1_rtbench.ko"
vermagic=$(modinfo -F vermagic "$work/kmod/rk1_rtbench.ko" | sed 's/ *$//')
[[ $vermagic == "$release SMP preempt_rt mod_unload aarch64" ]]
mkdir -p "$out"
install -m 0755 "$work/rk1-rtbench" "$out/rk1-rtbench"
install -m 0644 "$work/kmod/rk1_rtbench.ko" "$out/rk1_rtbench.ko"
version=$(sed -n 's/^#define TOOL_VERSION "\(.*\)"$/\1/p' "$here/rtbench.cpp")
abi=$(sed -n 's/^#define RTB_ABI_VERSION \([0-9]*\)$/\1/p' "$here/rtbench_abi.h")
python3 - "$out" "$version" "$abi" "$release" "$uts" "$vermagic" "$("$CXX" -dumpfullversion)" "$(basename "$sdk")" "$glibcxx" <<'PY'
import hashlib, json, sys, datetime
from pathlib import Path
out = Path(sys.argv[1])
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
manifest = dict(tool="rk1-rtbench", tool_version=sys.argv[2], abi=int(sys.argv[3]), kernel_release=sys.argv[4],
                kernel_uts_version=sys.argv[5], module_vermagic=sys.argv[6], gcc=sys.argv[7], sdk=sys.argv[8],
                max_glibcxx=sys.argv[9], built_utc=datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
                files={n: sha(out / n) for n in ("rk1-rtbench", "rk1_rtbench.ko")})
(out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
print(json.dumps(manifest, indent=2))
PY
