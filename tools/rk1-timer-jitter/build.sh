#!/usr/bin/env bash
set -euo pipefail
[[ $# == 4 ]] || { echo "usage: bash build.sh SDK_DIR KERNEL_SRC KERNEL_OUT NEW_DIST_DIR" >&2; exit 2; }
src=$(cd -- "$(dirname -- "$0")" && pwd -P)
sdk=$(realpath "$1"); ksrc=$(realpath "$2"); kout=$(realpath "$3")
dist=$(realpath -m "$4")
[[ ! -e $dist && ! -L $dist ]] || { echo "output exists: $dist" >&2; exit 1; }
source "$sdk/environment-setup.sh"
[[ $("$CC" -dumpmachine) == aarch64-openeuler-linux-gnu ]]
[[ $(realpath "$("$CC" -print-sysroot)") == "$(realpath "$RK1_SYSROOT")" ]]
release=$(cat "$kout/include/config/kernel.release")
# Kernel build identity, as `uname -v` reports it; jitter.py refuses another.
uts=$(sed -n 's/^#define UTS_VERSION "\(.*\)"$/\1/p' "$kout/include/generated/compile.h")
[[ -n $uts ]]
build_id=${RK1_BUILD_ID:-20261128-0245}
[[ $build_id =~ ^[0-9]{8}-[0-9]{4}$ ]]
[[ $release == 5.10.0-rk1-rt62 ]]
parent=$(dirname "$dist"); mkdir -p "$parent"
work=$(mktemp -d); staging=$(mktemp -d "$parent/.rk1-jitter-dist-XXXXXXXX")
trap 'rm -rf -- "$work" "$staging"' EXIT
kit="$work/rk1-timer-jitter"
mkdir "$kit"
"$CC" -std=gnu11 -O2 -Wall -Wextra -Werror "$src/probe.c" -o "$kit/jitter-probe"
cp -r "$src/kernel" "$work/kernel"
make -s -C "$ksrc" O="$kout" M="$work/kernel" ARCH=arm64 CROSS_COMPILE="$CROSS_COMPILE" modules
cp "$work/kernel/rk1_hrjitter.ko" "$kit/"
"$STRIP" --strip-debug "$kit/rk1_hrjitter.ko"
"$STRIP" "$kit/jitter-probe"
vermagic=$(modinfo -F vermagic "$kit/rk1_hrjitter.ko")
[[ $vermagic == "$release SMP preempt_rt mod_unload aarch64" || $vermagic == "$release SMP preempt_rt mod_unload aarch64 " ]]
"$READELF" -lW "$kit/jitter-probe" | grep -F '/lib/ld-linux-aarch64.so.1' >/dev/null
cp -r "$src"/{jitter.py,loads.py,report.py,report.html,board-example.json,README.md,vendor} "$kit/"
python3 - "$kit" "$sdk" "$release" "$vermagic" "$("$CC" -dumpfullversion)" "$uts" "$build_id" <<'PY'
from pathlib import Path
import hashlib, json, sys
kit,sdk=map(Path,sys.argv[1:3])
sha=lambda p:hashlib.sha256(p.read_bytes()).hexdigest()
meta=dict(sdk=sdk.name, sdk_lock_sha256=sha(sdk/"sdk.lock.tsv"), kernel=sys.argv[3],
          kernel_uts_version=sys.argv[6], image_build=sys.argv[7],
          module_vermagic=sys.argv[4].strip(), gcc=sys.argv[5], target="aarch64-openeuler-linux-gnu",
          elf_sha256=sha(kit/"jitter-probe"), module_sha256=sha(kit/"rk1_hrjitter.ko"))
(kit/"build.json").write_text(json.dumps(meta,indent=2)+"\n")
files=sorted(p for p in kit.rglob("*") if p.is_file())
(kit/"CONTENTS.sha256").write_text("".join(f"{sha(p)}  {p.relative_to(kit)}\n" for p in files))
PY
archive=rk1-timer-jitter-$build_id-aarch64.tar.gz
tar --sort=name --mtime="UTC ${build_id:0:8}" --owner=0 --group=0 --numeric-owner -C "$work" -czf "$staging/$archive" rk1-timer-jitter
cp "$kit/build.json" "$staging/"
(cd "$staging" && sha256sum "$archive" > SHA256SUMS)
mv -T "$staging" "$dist"
echo "$dist/$archive"
