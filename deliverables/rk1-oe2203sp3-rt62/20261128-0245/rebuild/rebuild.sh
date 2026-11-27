#!/usr/bin/env bash
# Recreate the light RK1 candidate from the archived inputs in a fresh workspace.
set -euo pipefail
[[ $# == 1 ]] || { echo 'Usage: rebuild.sh new-workspace-directory' >&2; exit 2; }
bundle=$(cd "$(dirname "$0")/.." && pwd -P)
work=$(realpath -m "$1")
[[ ! -e $work ]] || { echo "Choose a new directory: $work" >&2; exit 2; }
(cd "$bundle" && sha256sum --quiet -c rebuild/inputs.sha256)
mkdir -p "$work"
cd "$work"
id=20261128-0245
export TZ=UTC LC_ALL=C.UTF-8 PYTHONDONTWRITEBYTECODE=1
export RK1_WORK="$work/tmp/rk1-$id" RK1_DELIVERY="$work/deliverables/rk1-oe2203sp3-rt62/$id"
cache="$work/build-inputs"
frozen="$bundle/baseline/offline"
mkdir -p "$cache/host-tools" "$RK1_WORK" "$RK1_DELIVERY"/{kernel,rootfs,validation} board-input
tar --zstd -xf "$frozen/source-repositories.tar.zst" -C "$cache"
git clone --quiet --local "$cache/bsp.git" openEuler-RK3588-kernel
git clone --quiet --local "$cache/sbc.git" openeuler-sbc-sig
[[ $(git -C openEuler-RK3588-kernel rev-parse HEAD) == 2d3fca5f358ac25dcb6a951d551e0d7625ae76f8 ]]
[[ $(git -C openeuler-sbc-sig rev-parse HEAD) == 521f1ae01de979bf4c18d577be2c18cd1f2e9824 ]]
git -C openeuler-sbc-sig apply --whitespace=nowarn "$bundle/rebuild/sbc-rk1.patch"
mkdir -p openeuler-sbc-sig/scripts/build
tar --zstd -xf "$frozen/openeuler-cross-toolchain.tar.zst" -C openeuler-sbc-sig/scripts/build
tar --zstd -xf "$frozen/host-build-tools.tar.zst" -C "$cache/host-tools"
dpkg-deb -x "$frozen"/mtools_*.deb "$cache/host-tools"
cp -r "$bundle/rebuild/workspace/." "$work/"
cp "$frozen"/*.xlsx board-input/
export RK1_HOST_TOOLS="$cache/host-tools" EVB7_TOOLS_ENV="$cache/host.env"
cat >"$EVB7_TOOLS_ENV" <<'ENV'
export PATH="$RK1_HOST_TOOLS/usr/bin:$RK1_HOST_TOOLS/usr/sbin:$PATH"
export LD_LIBRARY_PATH="$RK1_HOST_TOOLS/usr/lib/x86_64-linux-gnu:${LD_LIBRARY_PATH:-}"
export BISON_PKGDATADIR="$RK1_HOST_TOOLS/usr/share/bison"
ENV
source "$EVB7_TOOLS_ENV"
python3 -c 'import openpyxl'
if ! docker image inspect sha256:6d547165c1a6dab57fd84ce7e55ed161d91212d8b9ce743db263999051aab3f2 \
        sha256:400a4873b838d1b89194d982c45e5fb3cda4593fbfd7e08a02e76b03b21166f0 >/dev/null 2>&1; then
    zstd -dc "$frozen/rootfs-builder-images.tar.zst" | docker image load
fi
cp -a --reflink=auto "$bundle"/rootfs/{rpms,*.lock.tsv} "$RK1_DELIVERY/rootfs/"
bash "$bundle/kernel/rebuild.sh" "$RK1_WORK/kernel-build"
ln -s "$RK1_WORK/kernel-build/src" "$RK1_WORK/kernel-src"
ln -s "$RK1_WORK/kernel-build/out" "$RK1_WORK/kernel-out"
ln -s "$RK1_WORK/kernel-build/modules" "$RK1_WORK/kernel-modules"
kernel="$RK1_WORK/kernel-out"
dtb="$kernel/arch/arm64/boot/dts/rockchip/rk3588-evb7-openEuler.dtb"
cp "$kernel/include/config/kernel.release" "$RK1_DELIVERY/kernel/KERNELRELEASE"
cmp "$bundle/kernel/Image" "$kernel/arch/arm64/boot/Image"
cmp "$bundle/kernel/rk3588-evb7-openEuler.dtb" "$dtb"
cmp "$bundle/kernel/config" "$kernel/.config"
for phase in userspace finalize initrd; do
    RK1_PHASE="$phase" bash openeuler-sbc-sig/scripts/build_rootfs.sh --spec rk1-light
done
cmp "$bundle/rootfs/light.final.rpm.tsv" "$RK1_DELIVERY/rootfs/light.final.rpm.tsv"
bash openeuler-sbc-sig/scripts/build.sh --board evb7-openEuler
cp "$RK1_DELIVERY/boot/image.sha256" "$RK1_DELIVERY/SHA256SUMS"
(cd "$RK1_DELIVERY" && sha256sum -c SHA256SUMS)
python3 tools/validate_rk1_release.py --kernel-tree "$RK1_WORK/kernel-src" --kernel-out "$kernel" \
    --modules-root "$RK1_WORK/kernel-modules" --dtb "$dtb" --image "$kernel/arch/arm64/boot/Image" \
    --initrd "$RK1_WORK/rootfs/initrd.img" --schematics "$frozen/3588资料（公开）.zip" \
    --disk "$RK1_DELIVERY/rk1-openEuler-22.03-LTS-SP3-aarch64-rt62.img.xz" \
    --sha256sums "$RK1_DELIVERY/SHA256SUMS" --scratch-dir "$RK1_WORK" \
    --json "$RK1_DELIVERY/validation/readback.json"
