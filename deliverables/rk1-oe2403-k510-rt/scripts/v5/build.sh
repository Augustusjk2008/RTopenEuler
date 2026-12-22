#!/usr/bin/env bash
source "$(dirname "$0")/env.sh"
test -f "$build/conf/rk1-v5.ready" || fail 'Run prepare.sh first'
exec 9>"$work/build.lock"
flock -n 9 || fail 'V5 build in progress'
check_sources
test "$(stat -c %a "$build/conf/rk1-initial.hash")" = 600
mounts=()
for pair in "seed:bringup" "seed-v2:base-v2" "seed-v3:base-v3-ssh" "seed-v4:independent"; do
    path=$old/build/build-rk3588-fc-rt-${pair#*:}
    if [[ $pair == seed-v4:* ]]; then path=$seed; fi
    if [[ -d $path/sstate-cache ]]; then
        mounts+=(--mount "type=bind,src=$(realpath "$path/sstate-cache"),dst=/home/openeuler/${pair%:*},readonly")
    fi
done
for dir in "$work"/src/*; do
    test -d "$dir" || continue
    mounts+=(--mount "type=bind,src=$(realpath "$dir"),dst=/home/openeuler/extra/${dir##*/},readonly")
done
docker run --rm -i --pull=never --network=none --cpus "${RK1_CPUS:-8}" \
    --mount "type=bind,src=$src,dst=/usr1/openeuler/src,readonly" \
    --mount "type=bind,src=$board,dst=/home/openeuler/rk1,readonly" \
    "${mounts[@]}" --mount "type=bind,src=$build,dst=/home/openeuler/audit/build" \
    -e PYTHONDONTWRITEBYTECODE=1 -e RK1_TASK="${1:-all}" "$container" bash -s <<'CONTAINER'
cd /home/openeuler/audit/build || exit 1
source /opt/buildtools/nativesdk/environment-setup-x86_64-openeulersdk-linux || exit 1
source /usr1/openeuler/src/yocto-poky/oe-init-build-env "$PWD" || exit 1
set -eo pipefail
case "$RK1_TASK" in
    fetch) bitbake -k --runall=fetch u-boot-rockchip openeuler-image ;;
    kernel) bitbake -c deploy linux-openeuler-rt ;;
    uboot) bitbake -c configure u-boot-rockchip; bitbake -c deploy u-boot-rockchip ;;
    rootfs) bitbake openeuler-image ;;
    rootfs-v5.1) bitbake -R /home/openeuler/rk1/yocto/conf/v5.1-stage.inc openeuler-image ;;
    graph) bitbake -g openeuler-image ;;
    all)
        bitbake -c configure u-boot-rockchip
        bitbake -c deploy u-boot-rockchip
        bitbake -c deploy linux-openeuler-rt
        bitbake openeuler-image ;;
    *) exit 2 ;;
esac
CONTAINER
