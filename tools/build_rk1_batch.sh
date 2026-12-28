#!/usr/bin/env bash
# Build one RK1 system batch with one command, starting from the inputs of an earlier batch.
#
#   bash tools/build_rk1_batch.sh --from BASE_ID [--id NEW_ID] [--tuning "o2 jump-label"]
#                                 [--uav-health BUNDLE|none] [STEP...]
#
# NEW_ID defaults to the current New Zealand time (YYYYMMDD-HHMM). With no STEP a new batch runs
# every step; a batch that is already prepared (e.g. to edit its kernel patches or rebuild.sh
# first) runs every step after prepare.
#
# --uav-health puts the health service into the image, exactly the files of BUNDLE, a published archive
# (NEW_ID-uavhealth1/rk1-uav-health-*.tar.gz, made with tools/uav-health/build-rk1.sh). "none" leaves it out.
# Without the option a new batch follows BASE. rootfs/uav-health.json records the bundle and its checksum;
# the choice can be changed until the rootfs step has run.
#
# Steps, in order:
#   prepare   new deliverables/rk1-oe2203sp3-rt62/NEW_ID and tmp/rk1-NEW_ID with BASE's kernel inputs
#             (patches, rt.fragment, tuning, rebuild.sh), package locks, signed RPM pool, can-utils source
#   locks     re-solve the package locks from configs/rk1/*.rpmlist on the frozen SP3 index; fetch the
#             signed RPMs that are new; record the change against BASE (validation/locks-vs-BASE.diff)
#   kernel    kernel/rebuild.sh, DTB against the interface workbook, kernel records and comparison with
#             BASE; stops when the kernel changed but uname -v did not
#   rootfs    can-utils, then the verify, userspace and finalize phases
#   image     disk image, SHA256SUMS
#   readback  read the disk image back and check it
#   windows   RKDevTool package NEW_ID-win1 (docs/rk1-rkdevtool-windows.txt must name NEW_ID)
#   qemu      the six QEMU tests, and a seventh when the image has the health service (validation/qemu);
#             one VM at a time, QEMU_JOBS=N runs N at once
#   compare   root file system and boot files against BASE (validation/compare-BASE.json)
#   modkit    module-build kit for this kernel in NEW_ID-modkit1, unless a kit for it exists;
#             RK1_MODKIT_EXTRA="KSRC KOUT ..." adds kits for further kernels to the same folder
#   finish    sbc-rk1.patch, kernel/SHA256SUMS, validation/build-summary.json
#
# Each step logs to tmp/rk1-NEW_ID/logs/STEP.log; the console shows the step summaries. A failed
# step can be run again once its never-delivered outputs are removed. The batch README and the
# Windows guide's change log are written by hand; the summary gives the numbers they need.
# Host: x86-64 Linux with Docker (no sudo), qemu-system-aarch64, debugfs, dtc, xz, curl.
set -Eeuo pipefail
SELF=$(realpath "$0")
W=$(cd "$(dirname "$SELF")/.." && pwd -P)
cd "$W"
R=$W/deliverables/rk1-oe2203sp3-rt62
SBC=$W/openeuler-sbc-sig/scripts
SPEC=$SBC/configs/rk1
BUILDER=${RK1_BUILDER_IMAGE:-sha256:6d547165c1a6dab57fd84ce7e55ed161d91212d8b9ce743db263999051aab3f2}
SP3_INDEX=$R/20261128-0245/rootfs/repository-metadata.tar.xz
MTOOLS_DEB=$W/deliverables/irtos-1.0/sources/mtools_4.0.43-1build1_amd64.deb
SCHEMATICS="$R/20261128-0245/baseline/offline/3588资料（公开）.zip"
DTB=arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dtb
DISK=rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz
QEMU_TESTS=(qemu-userspace qemu-rt-push qemu-rt-settings qemu-data-partition qemu-debug-port qemu-root-fsck)
ALL_STEPS=(prepare locks kernel rootfs image readback windows qemu compare modkit finish)
export TZ=UTC LC_ALL=C.UTF-8 PYTHONDONTWRITEBYTECODE=1
export CROSS_COMPILE=${CROSS_COMPILE:-$W/openeuler-sbc-sig/scripts/build/openeuler_gcc_arm64le/bin/aarch64-openeuler-linux-gnu-}

die() { echo "build_rk1_batch: $*" >&2; exit 1; }
log() { printf '\n==== %s  %s\n' "$(date -u +%H:%M:%S)" "$*"; }
note() { echo ">> $*"; }   # summary lines, shown on the console

base= id= tuning= tuning_set=0 uav_health= steps=()
while (( $# )); do
    case $1 in
    --from) base=${2:?}; shift 2 ;;
    --id) id=${2:?}; shift 2 ;;
    --tuning) tuning=${2-}; tuning_set=1; shift 2 ;;
    --uav-health) uav_health=${2:?}; shift 2 ;;
    -h|--help) sed -n '2,/^# Host:/p' "$SELF" | sed 's/^# \{0,1\}//'; exit 0 ;;
    -*) die "unknown option: $1" ;;
    *) steps+=("$1"); shift ;;
    esac
done
id=${id:-$(TZ=Pacific/Auckland date +%Y%m%d-%H%M)}
[[ $id =~ ^[0-9]{8}-[0-9]{4}$ ]] || die "batch id must be YYYYMMDD-HHMM: $id"
D=$R/$id T=$W/tmp/rk1-$id
export RK1_WORK=$T RK1_DELIVERY=$D
if (( ! ${#steps[@]} )); then
    if [[ -e $D ]]; then steps=("${ALL_STEPS[@]:1}"); else steps=("${ALL_STEPS[@]}"); fi
fi
for s in "${steps[@]}"; do
    [[ " ${ALL_STEPS[*]} " == *" $s "* ]] || die "unknown step: $s (steps: ${ALL_STEPS[*]})"
done
if [[ -z $base && -f $T/batch.env ]]; then base=$(sed -n 's/^base=//p' "$T/batch.env"); fi
[[ -n $base ]] || die "give the batch to start from: --from BASE_ID"
B=$R/$base
[[ -d $B/kernel && -d $B/rootfs ]] || die "not a batch folder: $B"
if [[ ${steps[0]} != prepare && ! -f $T/batch.env ]]; then die "batch $id is not prepared; run the prepare step first"; fi

# uname -v of a kernel tree, or of a batch from its rebuild.sh and TUNING when its tree is gone
uts_of_tree() { sed -n 's/^#define UTS_VERSION "\(.*\)"$/\1/p' "$1/include/generated/compile.h"; }
uts_of_batch() {
    local dir=$1 ts version=1 names
    if [[ -f $W/tmp/rk1-${dir##*/}/kernel-out/include/generated/compile.h ]]; then
        uts_of_tree "$W/tmp/rk1-${dir##*/}/kernel-out"; return
    fi
    ts=$(sed -n "s/.*KBUILD_BUILD_TIMESTAMP='\([^']*\)'.*/\1/p" "$dir/kernel/rebuild.sh" | head -n 1)
    [[ -f $dir/kernel/TUNING ]] && names=$(grep -v '^#' "$dir/kernel/TUNING" | xargs) || names=
    [[ -z $names ]] || version=1+${names// /+}
    echo "#$version SMP PREEMPT_RT $ts"
}
image_of_batch() { python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["boot_sha256"]["Image"])' "$1/validation/readback.json"; }
need_docker() { docker image inspect "$BUILDER" >/dev/null 2>&1 || die "Docker or the builder image $BUILDER is not available"; }

# A new pin has to agree with the published list. When reusing one, verify all three copies of the digest.
checked_uav_health() {
    python3 -I - "$R" "$1" "$2" <<'PY'
import hashlib, json, sys
from pathlib import Path

root, mode, source = Path(sys.argv[1]), sys.argv[2], Path(sys.argv[3])
pin = json.loads(source.read_text()) if mode == "record" else None
bundle = (root / pin["bundle"] if pin is not None else source).resolve()
if not bundle.is_relative_to(root) or bundle.parent == root or not bundle.is_file() or not bundle.match("rk1-uav-health-*.tar.gz"):
    sys.exit(f"--uav-health needs a published bundle below {root}: {bundle}")
listing = bundle.parent / "SHA256SUMS"
with bundle.open("rb") as file:
    digest = hashlib.file_digest(file, "sha256").hexdigest()
if not listing.is_file() or f"{digest}  {bundle.name}" not in listing.read_text().splitlines():
    sys.exit(f"missing or incorrect published checksum for {bundle} in {listing}")
record = {"bundle": str(bundle.relative_to(root)), "sha256": digest}
if mode == "record":
    if record != pin:
        sys.exit(f"the health bundle differs from the pin in {source}")
    print(bundle)
else:
    print(json.dumps(record, indent=1))
PY
}

# Validate before creating a batch or replacing an existing choice.
health_record=
if [[ -n $uav_health && $uav_health != none ]]; then
    health_record=$(checked_uav_health bundle "$uav_health")
elif [[ -z $uav_health && ${steps[0]} == prepare && -f $B/rootfs/uav-health.json ]]; then
    checked_uav_health record "$B/rootfs/uav-health.json" >/dev/null
fi

choose_uav_health() {
    local record=$D/rootfs/uav-health.json
    if [[ -z $uav_health ]]; then
        [[ ! -f $B/rootfs/uav-health.json ]] || cp "$B/rootfs/uav-health.json" "$record"
        return
    fi
    [[ ! -e $D/rootfs/light.final.img.xz ]] || die "the root file system of $id is built already; the health service cannot be changed any more"
    if [[ $uav_health == none ]]; then rm -f "$record"; return; fi
    printf '%s\n' "$health_record" > "$record.new"
    mv "$record.new" "$record"
}
# Prints the path of the recorded bundle after checking it; nothing when the batch has no health service.
uav_health_bundle() {
    local record=$D/rootfs/uav-health.json
    [[ -f $record ]] || return 0
    checked_uav_health record "$record"
}

step_prepare() {
    [[ ! -e $D && ! -e $D-win1 && ! -e $D-modkit1 ]] || die "$D exists: published outputs are never overwritten; choose another --id"
    if [[ -e $T ]] && [[ -n $(ls -A "$T" | grep -v '^logs$' || true) ]]; then die "work folder is not empty: $T"; fi
    mkdir -p "$D/kernel" "$D/rootfs" "$D/validation" "$T/rootfs"
    cp -a "$B/kernel/patches" "$D/kernel/"
    cp "$B/kernel/rt.fragment" "$B/kernel/rebuild.sh" "$B/kernel/KERNELRELEASE" "$D/kernel/"
    [[ ! -d $B/kernel/tuning ]] || cp -a "$B/kernel/tuning" "$D/kernel/"
    [[ ! -f $B/kernel/TUNING ]] || cp "$B/kernel/TUNING" "$D/kernel/"
    if (( tuning_set )); then
        [[ -f $D/kernel/TUNING ]] || die "batch $base has no tuning switch (kernel/TUNING)"
        { grep '^#' "$D/kernel/TUNING"; [[ -z $tuning ]] || echo "$tuning"; } > "$D/kernel/TUNING.new"
        mv "$D/kernel/TUNING.new" "$D/kernel/TUNING"
    fi
    cp "$B"/rootfs/*.lock.tsv "$D/rootfs/"
    cp -a "$B/rootfs/base-src" "$D/rootfs/"
    # The signed RPM pool: hard links on the same file system (new archives never touch BASE's folder).
    if [[ $(stat -c %d "$B/rootfs/rpms") == "$(stat -c %d "$D/rootfs")" ]]; then
        cp -al "$B/rootfs/rpms" "$D/rootfs/"
    else
        cp -a "$B/rootfs/rpms" "$D/rootfs/"
    fi
    choose_uav_health
    # mtools for the boot FAT (packing, readback, Windows package), from the frozen IRTOS 1.0 sources.
    mkdir -p "$T/pack/tools"
    dpkg-deb -x "$MTOOLS_DEB" "$T/pack/tools"
    printf 'base=%s\n' "$base" > "$T/batch.env"
    note "batch $id prepared from $base: kernel inputs, $(ls "$D"/rootfs/*.lock.tsv | wc -l) package locks," \
         "$(ls "$D/rootfs/rpms" | wc -l) signed RPMs, can-utils source"
    note "kernel tuning: $(grep -v '^#' "$D/kernel/TUNING" 2>/dev/null | xargs || true)" \
         "(edit ${D#"$W"/}/kernel before the kernel step to change the kernel; a changed kernel needs a new" \
         "KBUILD_BUILD_TIMESTAMP in kernel/rebuild.sh)"
}

step_locks() {
    need_docker
    local mirror=$T/rootfs/mirror
    rm -rf "$mirror"
    mkdir -p "$mirror"
    tar -xJf "$SP3_INDEX" -C "$mirror"
    docker run --rm --network none -v "$T/rootfs:/work" -v "$D/rootfs:/delivery" -v "$SPEC:/tool:ro" \
        --entrypoint python3 "$BUILDER" /tool/resolve.py
    python3 "$SPEC/tool-packages.py" "$mirror" "$D/rootfs"
    python3 "$SPEC/fetch.py" "$D/rootfs"
    python3 - "$B/rootfs" "$D/rootfs" "$D/validation/locks-vs-$base.diff" <<'PY'
import csv, sys
from pathlib import Path
old, new, out = map(Path, sys.argv[1:])
def nevras(path):
    with path.open() as f:
        return {row["NEVRA"] for row in csv.DictReader(f, delimiter="\t")}
locks = sorted(p.name for p in new.glob("*.lock.tsv"))
wanted = set()
lines = []
for name in locks:
    with (new / name).open() as f:
        wanted |= {row["URL"].rsplit("/", 1)[-1] for row in csv.DictReader(f, delimiter="\t")}
    a = nevras(old / name) if (old / name).exists() else set()
    b = nevras(new / name)
    for n in sorted(a - b):
        lines.append(f"{name}\t-{n}")
    for n in sorted(b - a):
        lines.append(f"{name}\t+{n}")
    print(f">> {name}: {len(b)} packages" + (f" ({', '.join(('+' + n) for n in sorted(b - a))}"
          f"{', ' if (b - a) and (a - b) else ''}{', '.join(('-' + n) for n in sorted(a - b))})" if a != b else ", unchanged"))
out.write_text("".join(l + "\n" for l in lines) if lines else "no change\n")
# The pool keeps exactly the archives the locks name (hard links: BASE keeps its own).
removed = [p for p in (new / "rpms").iterdir() if p.name not in wanted]
for p in removed:
    p.unlink()
missing = sorted(wanted - {p.name for p in (new / "rpms").iterdir()})
if missing:
    sys.exit(f"archives missing after fetch: {missing}")
print(f">> RPM pool: {len(wanted)} archives" + (f", {len(removed)} no longer used removed" if removed else ""))
PY
}

step_kernel() {
    local kb=$T/kernel-build
    [[ ! -e $kb ]] || die "$kb exists; to build the kernel again remove it (never delivered):" \
        "git -C openEuler-RK3588-kernel worktree remove --force $kb/src && rm -rf $kb"
    mkdir -p "$D/kernel/logs"
    if ! JOBS=${JOBS:-$(nproc)} bash "$D/kernel/rebuild.sh" "$kb" > "$D/kernel/logs/rebuild.log" 2>&1; then
        tail -n 40 "$D/kernel/logs/rebuild.log"; die "kernel build failed (kernel/logs/rebuild.log)"
    fi
    for k in src out modules; do ln -sfn "$kb/$k" "$T/kernel-$k"; done
    python3 tools/validate_evb7_stage1.py --kernel-tree "$T/kernel-src" --dtb "$T/kernel-out/$DTB" \
        --kernel-config "$T/kernel-out/.config" > "$D/kernel/logs/stage1.log"
    note "device tree against the interface workbook: $(tail -n 1 "$D/kernel/logs/stage1.log")"
    cp "$T/kernel-out/$DTB" "$D/kernel/rk3588-evb7-openEuler.dtb"
    cp "$T/kernel-out/.config" "$D/kernel/config"
    local uts image base_uts base_image
    uts=$(uts_of_tree "$T/kernel-out")
    image=$(sha256sum < "$T/kernel-out/arch/arm64/boot/Image" | cut -d' ' -f1)
    base_uts=$(uts_of_batch "$B")
    base_image=$(image_of_batch "$B")
    local base_tree=
    [[ ! -f $W/tmp/rk1-$base/kernel-out/.config ]] || base_tree=$(realpath "$W/tmp/rk1-$base/kernel-out")
    python3 - "$T/kernel-out" "$B" "$base" "$base_image" "$base_tree" "$D/kernel/compare.tsv" "$uts" <<'PY'
import hashlib, json, sys
from pathlib import Path
new, batch, base, base_image, base_tree, out, uts = sys.argv[1:]
new, batch = Path(new).resolve(), Path(batch)
h = lambda p: hashlib.sha256(Path(p).read_bytes()).hexdigest()
dtb = "arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dtb"
rows = [("Image", h(new / "arch/arm64/boot/Image"), base_image),
        ("config", h(new / ".config"), h(batch / "kernel/config")),
        ("dtb", h(new / dtb), h(batch / "kernel/rk3588-evb7-openEuler.dtb"))]
lines = [f"# Kernel outputs compared with {base}" + (f" (its kernel tree)" if base_tree else " (its delivered records)")]
for name, a, b in rows:
    lines.append(f"{name}\t{a}\t{'identical' if a == b else 'changed'}")
if base_tree:
    old = Path(base_tree)
    for name in ("System.map", "Module.symvers"):
        a, b = h(new / name), h(old / name)
        lines.append(f"{name}\t{a}\t{'identical' if a == b else 'changed'}")
    mods_new = new.parent / "modules"
    mods_old = old.parent / "modules"
    rel = lambda root: {str(p.relative_to(root)): h(p) for p in root.rglob("*.ko")}
    a, b = rel(mods_new), rel(mods_old)
    same = sum(1 for k in a if b.get(k) == a[k])
    lines.append(f"modules\t{len(a)} files\t{same} identical" + ("" if set(a) == set(b) else "\tmodule lists differ"))
lines.append(f"uname -v\t{uts}")
Path(out).write_text("\n".join(lines) + "\n")
for l in lines[1:]:
    print(">> " + l.replace("\t", "  "))
PY
    if [[ -n $base_tree ]]; then
        local tmpd; tmpd=$(mktemp -d)
        dtc -q -I dtb -O dts -o "$tmpd/old.dts" "$base_tree/$DTB"
        dtc -q -I dtb -O dts -o "$tmpd/new.dts" "$T/kernel-out/$DTB"
        diff -u --label "$base" --label "$id" "$tmpd/old.dts" "$tmpd/new.dts" > "$D/kernel/dtb-diff-$base.txt" || true
        rm -rf "$tmpd"
        [[ -s $D/kernel/dtb-diff-$base.txt ]] || echo "identical" > "$D/kernel/dtb-diff-$base.txt"
    fi
    if [[ $image != "$base_image" && $uts == "$base_uts" ]]; then
        die "the kernel differs from $base but uname -v is still '$uts': set a new KBUILD_BUILD_TIMESTAMP" \
            "in ${D#"$W"/}/kernel/rebuild.sh, remove ${kb#"$W"/} and run the kernel step again"
    fi
    if ! grep -qF "\"kernel_uts_version\": \"$uts\"" "$W/tools/rk1-rtbench/desktop/board-bundle/manifest.json"; then
        note "NEW KERNEL '$uts': rebuild the RTBench bundle for every supported kernel" \
             "(tools/rk1-rtbench/board/build.sh SDK KSRC KOUT ...) before delivering this batch"
    fi
}

step_rootfs() {
    need_docker
    [[ -e $T/kernel-out/.config ]] || die "run the kernel step first"
    mkdir -p "$T/rootfs"
    local health
    health=$(uav_health_bundle)
    if [[ -n $health ]]; then
        rm -rf "$T/uav-health"
        mkdir "$T/uav-health"
        tar -xzf "$health" -C "$T/uav-health"
        export RK1_UAV_HEALTH_STAGE=$T/uav-health/$(basename "$health" .tar.gz)   # inside.sh installs it
        note "health service: ${health#"$R"/}"
    else
        unset RK1_UAV_HEALTH_STAGE
        note "health service: none"
    fi
    bash "$SPEC/build-can-utils.sh"
    for phase in verify userspace finalize; do
        log "root file system, phase $phase"
        RK1_PHASE=$phase bash "$SBC/build_rootfs.sh" --spec rk1-light
    done
    note "root file system: $(grep -c . "$D/rootfs/light.final.rpm.tsv") packages; $(cat "$D/rootfs/light.final.metrics" | tr '\n' ' ')"
}

step_image() {
    RK1_BUILD_ID=$id bash "$SBC/build.sh" --board evb7-openEuler
    cp "$D/boot/image.sha256" "$D/SHA256SUMS"
    note "disk image: $(grep -F "$DISK" "$D/SHA256SUMS" | cut -d' ' -f1)  $(stat -c %s "$D/$DISK") bytes"
}

step_readback() {
    local k=$T/kernel-out
    PATH=$T/pack/tools/usr/bin:$PATH python3 tools/validate_rk1_release.py --kernel-tree "$T/kernel-src" \
        --kernel-out "$k" --modules-root "$T/kernel-modules" --dtb "$k/$DTB" --image "$k/arch/arm64/boot/Image" \
        --schematics "$SCHEMATICS" --disk "$D/$DISK" --sha256sums "$D/SHA256SUMS" --scratch-dir "$T" \
        --json "$D/validation/readback.json"
    note "readback: $(python3 -c 'import json,sys; d=json.load(open(sys.argv[1])); print(d["modules"]["count"], "modules,", d["verified_schematic_balls"], "schematic balls, boot files", ", ".join(sorted(d["boot_sha256"])))' "$D/validation/readback.json")"
}

step_windows() {
    if ! sed -n 2p docs/rk1-rkdevtool-windows.txt | grep -qF "系统批次 $id"; then
        die "docs/rk1-rkdevtool-windows.txt becomes README-Windows.txt of the package: name batch $id" \
            "on its second line and add a change-log entry first"
    fi
    if [[ ! -e $D-win1/update.img ]]; then
        PATH=$T/pack/tools/usr/bin:$PATH PYTHONPATH=tools python3 tools/build_rk1_rkdevtool.py "$D-win1" --release "$D"
    fi
    # Record what changed against BASE's Windows package (the packer itself already unpacked the RKFW
    # and RKAF again and matched the loader and all six members against their inputs).
    python3 - "$D-win1" "$R/$base-win1" "$id" "$base" <<'PY'
import hashlib, json, sys
from pathlib import Path
new, old, bid, base = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3], sys.argv[4]
comp = json.loads((new / "components.json").read_text())
zip_path = next(new.glob("*.zip"))
sha = lambda p: hashlib.sha256(p.read_bytes()).hexdigest()
record = {
    "build": new.name, "source_linux_release": bid, "source_linux_image_sha256": comp["linux_input_sha256"],
    "zip": {"name": zip_path.name, "bytes": zip_path.stat().st_size, "sha256": sha(zip_path)},
    "update.img": {"bytes": comp["firmware_bytes"], "sha256": comp["firmware_sha256"]},
    "gpt": comp["gpt"],
    "readback": "build_rk1_rkdevtool.py unpacked the RKFW and RKAF again; loader and all six members match their inputs",
}
if (old / "components.json").exists():
    prev = json.loads((old / "components.json").read_text())
    m, pm = comp["members_sha256"], prev["members_sha256"]
    same = {name: m[name] == pm.get(name) for name in ("MiniLoaderAll.bin", "uboot.img", "package-file")}
    same["gpt positions and names (so /data stays where it was)"] = comp["gpt"] == prev["gpt"]
    same["files in boot.img (Image, DTB, extlinux.conf)"] = comp["fat_files_sha256"] == prev["fat_files_sha256"]
    same["U-Boot FIT components (ATF, OP-TEE, U-Boot, its FDT)"] = comp["fit_components_sha256"] == prev["fit_components_sha256"]
    same["U-Boot boot command"] = comp["uboot_control_bootcmd"] == prev["uboot_control_bootcmd"]
    same["changed members"] = sorted(n for n in m if m[n] != pm.get(n))
    record[f"same_as_{base}-win1"] = same
    print(">> against " + base + "-win1: " + ", ".join(k.split(" (")[0] + (" same" if v else " CHANGED")
          for k, v in same.items() if isinstance(v, bool)) + "; changed members: " + ", ".join(same["changed members"]))
    if not same["gpt positions and names (so /data stays where it was)"]:
        sys.exit("partition positions or names differ from the previous Windows package: a reflash would lose /data")
(new / "verification.json").write_text(json.dumps(record, indent=2, ensure_ascii=False) + "\n")
PY
    note "Windows package: update.img $(tr -d '\r' < "$D-win1/SHA256SUMS.txt" | sed -n 's/  update.img$//p')," \
         "zip $(cut -d' ' -f1 "$D-win1"/*.zip.sha256)"
}

step_qemu() {
    local q=$T/qemu img=$T/kernel-out/arch/arm64/boot/Image dtb=$T/kernel-out/arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dtb root=$T/rootfs/rootfs.img t
    local jobs=${QEMU_JOBS:-1}
    [[ -f $root ]] || die "run the rootfs step first"
    [[ -f $dtb ]] || die "run the kernel step first"
    [[ $jobs =~ ^[1-9]$ ]] || die "QEMU_JOBS must be 1 to 9: $jobs"
    mkdir -p "$q" "$D/validation/qemu"
    RK1_UAV_HEALTH_BUNDLE=$(uav_health_bundle)
    export RK1_UAV_HEALTH_BUNDLE
    [[ -z $RK1_UAV_HEALTH_BUNDLE ]] || QEMU_TESTS+=(qemu-uav-health)
    local -a pids=()
    for t in "${QEMU_TESTS[@]}"; do
        while (( $(jobs -rp | wc -l) >= jobs )); do sleep 1; done
        RK1_QEMU_DTB=$dtb python3 "$SPEC/$t.py" "$img" - "$root" "$q/$t.serial.log" > "$q/$t.json" 2> "$q/$t.stderr" &
        pids+=($!)
    done
    local rc=0 i
    for i in "${!QEMU_TESTS[@]}"; do
        t=${QEMU_TESTS[$i]}
        if wait "${pids[$i]}"; then
            note "$t: pass"; echo "$t 0" >> "$q/exit-codes"
        else
            rc=1; note "$t: FAILED"; tail -n 5 "$q/$t.stderr"; echo "$t 1" >> "$q/exit-codes"
        fi
    done
    for t in "${QEMU_TESTS[@]}"; do
        [[ ! -s $q/$t.json ]] || cp "$q/$t.json" "$D/validation/qemu/"
        [[ ! -s $q/$t.serial.log ]] || xz -T2 -c "$q/$t.serial.log" > "$D/validation/qemu/$t.serial.log.xz"
    done
    local left
    left=$(pgrep -a qemu-system | grep -F "$T" || true)   # names are cut at 15 characters
    [[ -z $left ]] || note "QEMU still running after the tests (end these by PID): $left"
    return $rc
}

step_compare() {
    need_docker
    local c=$T/compare base_img=$B/rootfs/light.final.img.xz
    [[ -f $base_img ]] || die "$base has no root file system image to compare with ($base_img)"
    mkdir -p "$c"
    xz -dc "$base_img" > "$c/base.img"
    # Both images dumped as root in the builder container so ownership is compared too.
    docker run --rm --network none -v "$c:/cmp" -v "$T/rootfs/rootfs.img:/new.img:ro" -v "$SPEC:/tool:ro" \
        --entrypoint bash "$BUILDER" -c 'set -euo pipefail; mkdir /tmp/base /tmp/new
            debugfs -R "rdump / /tmp/base" /cmp/base.img >/dev/null 2>&1
            debugfs -R "rdump / /tmp/new" /new.img >/dev/null 2>&1
            test -s /tmp/base/etc/os-release && test -s /tmp/new/etc/os-release
            python3 /tool/compare-rootfs.py /tmp/base /tmp/new > /cmp/rootfs.json || true'
    rm -f "$c/base.img"
    python3 - "$B" "$D" "$base" "$c/rootfs.json" <<'PY'
import json, sys
from pathlib import Path
b, d, base, rootfs = Path(sys.argv[1]), Path(sys.argv[2]), sys.argv[3], json.loads(Path(sys.argv[4]).read_text())
rb_old, rb_new = (json.loads((x / "validation/readback.json").read_text()) for x in (b, d))
lay_old, lay_new = (json.loads((x / "boot/image-layout.json").read_text()) for x in (b, d))
bounds = lambda lay: [(p["name"], p["start"], p["size"]) for p in lay["gpt"]["partitions"]]
result = {
    "compared_with": base,
    "kernel": (d / "kernel/compare.tsv").read_text().splitlines(),
    "same_boot_files": {k: rb_new["boot_sha256"][k] == rb_old["boot_sha256"].get(k) for k in rb_new["boot_sha256"]},
    "gpt_bounds_identical": bounds(lay_old) == bounds(lay_new),
    "rootfs": {"compared_with": f"{base}/rootfs/light.final.img.xz",
               "method": "both images dumped with debugfs rdump as root in the builder container, then configs/rk1/compare-rootfs.py",
               **rootfs},
}
(d / f"validation/compare-{base}.json").write_text(json.dumps(result, indent=1, ensure_ascii=False) + "\n")
print(f">> boot files: " + ", ".join(f"{k} {'same' if v else 'changed'}" for k, v in result["same_boot_files"].items()))
print(f">> partition bounds identical to {base}: {result['gpt_bounds_identical']}")
print(f">> root file system: {rootfs['paths_compared']} paths, {len(rootfs['differences'])} differ: " + ", ".join(rootfs["differences"]))
if rootfs["critical_differences"]:
    print(">> critical differences (programs, modules, units, fstab, shadow): " + ", ".join(rootfs["critical_differences"]))
if not result["gpt_bounds_identical"]:
    sys.exit("partition geometry changed: a reflash would format /data")
PY
}

step_modkit() {
    local uts image existing
    uts=$(uts_of_tree "$T/kernel-out")
    image=$(sha256sum < "$T/kernel-out/arch/arm64/boot/Image" | cut -d' ' -f1)
    existing=$(python3 - "$R" "$uts" "$image" <<'PY'
import json, sys
from pathlib import Path
root, uts, image = Path(sys.argv[1]), sys.argv[2], sys.argv[3]
for kits in sorted(root.glob("*-modkit*/kits.json")):
    for kit in json.loads(kits.read_text()):
        if kit["uts_version"] == uts and kit["image_sha256"] == image:
            print(f"{kits.parent.name}/{kit['file']}")
            sys.exit()
PY
)
    if [[ -n $existing && -z ${RK1_MODKIT_EXTRA:-} ]]; then
        note "module-build kit for this kernel: $existing (already delivered)"
        printf '{\n "uts_version": "%s",\n "kit": "%s"\n}\n' "$uts" "$existing" > "$D/validation/modkit.json"
        return
    fi
    # shellcheck disable=SC2086  # RK1_MODKIT_EXTRA is a list of KSRC KOUT paths
    python3 tools/build_rk1_modkit.py "$D-modkit1" "$T/kernel-src" "$T/kernel-out" ${RK1_MODKIT_EXTRA:-}
    local kit
    kit=$(python3 -c 'import json,sys; print(next(k["file"] for k in json.load(open(sys.argv[1])) if k["uts_version"] == sys.argv[2]))' \
          "$D-modkit1/kits.json" "$uts")
    printf '{\n "uts_version": "%s",\n "kit": "%s"\n}\n' "$uts" "$id-modkit1/$kit" > "$D/validation/modkit.json"
    note "module-build kits in $id-modkit1: $(python3 -c 'import json,sys; print(", ".join(k["file"] for k in json.load(open(sys.argv[1]))))' "$D-modkit1/kits.json")"
}

step_finish() {
    # SBC script changes against upstream 521f1ae, new files included. A temporary index keeps the
    # checkout's own index untouched.
    local idx sbc=$W/openeuler-sbc-sig
    idx=$(mktemp)
    cp "$sbc/.git/index" "$idx"
    GIT_INDEX_FILE=$idx git -C "$sbc" add -A scripts
    GIT_INDEX_FILE=$idx git -C "$sbc" diff --cached 521f1ae -- scripts > "$D/sbc-rk1.patch"
    rm -f "$idx"
    (cd "$D/kernel" && sha256sum rk3588-evb7-openEuler.dtb config KERNELRELEASE patches/*.patch rt.fragment \
        $(ls TUNING tuning/*.cfg 2>/dev/null) rebuild.sh > SHA256SUMS)
    python3 - "$D" "$id" "$base" "$T" <<'PY'
import datetime, json, re, sys
from pathlib import Path
d, bid, base, t = Path(sys.argv[1]), sys.argv[2], sys.argv[3], Path(sys.argv[4])
read = lambda p: json.loads(p.read_text()) if p.exists() else None
win = Path(str(d) + "-win1")
compile_h = (t / "kernel-out/include/generated/compile.h").read_text()
layout = read(d / "boot/image-layout.json") or {}
codes = {}
if (t / "qemu/exit-codes").exists():
    for line in (t / "qemu/exit-codes").read_text().split("\n"):
        if line:
            name, code = line.split()
            codes[name] = "pass" if code == "0" else "fail"
summary = {
    "batch": bid, "built_from": base,
    "finished_utc": datetime.datetime.now(datetime.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ"),
    "kernel": {"release": (d / "kernel/KERNELRELEASE").read_text().strip(),
               "uts_version": re.search(r'UTS_VERSION "(.*)"', compile_h).group(1),
               "compare": (d / "kernel/compare.tsv").read_text().splitlines()[1:]},
    "disk": {"file": "rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz",
             "sha256": layout.get("image_sha256"), "bytes": layout.get("compressed_bytes"),
             "partition_sha256": layout.get("partition_sha256"), "capacity": layout.get("capacity")},
    "packages": sum(1 for _ in (d / "rootfs/light.final.rpm.tsv").open()) if (d / "rootfs/light.final.rpm.tsv").exists() else None,
    "uav_health": read(d / "rootfs/uav-health.json"),
    "locks_vs_base": (d / f"validation/locks-vs-{base}.diff").read_text().splitlines() if (d / f"validation/locks-vs-{base}.diff").exists() else None,
    "windows": {"update_img_sha256": next((l.split()[0] for l in (win / "SHA256SUMS.txt").read_text().splitlines() if l.endswith("update.img")), None) if win.exists() else None,
                "zip_sha256": next(iter(p.read_text().split()), None) if win.exists() and (p := next(win.glob("*.zip.sha256"), None)) else None},
    "qemu": codes,
    "compare": read(d / f"validation/compare-{base}.json"),
    "modkit": read(d / "validation/modkit.json"),
}
(d / "validation/build-summary.json").write_text(json.dumps(summary, indent=1, ensure_ascii=False) + "\n")
print(f">> batch {bid} from {base}: kernel {summary['kernel']['uts_version']}")
print(f">> disk image {summary['disk']['sha256']}  {summary['disk']['bytes']} bytes")
w = summary["windows"]
print(f">> update.img {w['update_img_sha256']}  zip {w['zip_sha256']}")
print(f">> QEMU: " + ", ".join(f"{k} {v}" for k, v in codes.items()))
PY
}

run_step() {
    local s=$1 logf=$T/logs/$1.log rc
    mkdir -p "$T/logs"
    log "$s  (log: ${logf#"$W"/})"
    # A separate shell with errexit of its own: a step stops at its first failing command.
    set +e
    ( set -Eeuo pipefail; trap 'echo "failed at line $LINENO: $BASH_COMMAND" >&2' ERR; "step_$s" ) > "$logf" 2>&1
    rc=$?
    set -e
    grep '^>> ' "$logf" | sed 's/^>> /   /' || true
    if (( rc )); then
        echo "---- step $s failed; last lines of ${logf#"$W"/}:" >&2
        grep -v '^>> ' "$logf" | tail -n 30 >&2
        exit 1
    fi
}

# Bash reads a script while it runs it: with the braces and the exit, editing this file does not disturb a running batch.
{
    [[ -z $uav_health || ${steps[0]} == prepare ]] || choose_uav_health
    log "batch $id from $base, steps: ${steps[*]}"
    for s in "${steps[@]}"; do run_step "$s"; done
    log "done: ${steps[*]}"
    exit 0
}
