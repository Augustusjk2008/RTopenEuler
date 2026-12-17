#!/usr/bin/env bash
source "$(dirname "$0")/common.sh"
task=${1:-all}
case "$task" in
    all|kernel|dtb|rootfs|uboot|fetch) ;;
    *) fail "Usage: build.sh [all|kernel|dtb|rootfs|uboot|fetch]" ;;
esac
[[ -f "$build/conf/access.mode" ]] || fail "Run setup.sh first"
exec 9>"$build/rk1.lock"
flock -n 9 || fail "This build directory is busy"
mode=$(cat "$build/conf/access.mode")
[[ $(cat "$build/conf/source.path") == "$src" ]] || fail "RK1_SRC changed"
check_sources
case "$mode" in
    offline) net=none; access=,readonly ;;
    online) net=bridge; access= ;;
    *) fail "Invalid mode" ;;
esac
hash=$build/conf/rk1-initial.hash
if [[ ! -s $hash ]]; then
    (umask 077
     read -rs -p "Initial root password for this private build: " initial
     echo >&2
     [[ -n $initial ]]
     printf '%s\n' "$initial" | openssl passwd -6 -stdin > "$hash")
fi
[[ ! -L $hash && $(stat -c %a "$hash") == 600 ]] || fail "Expected a private 0600 hash file"
image=$container
docker run --rm -i --pull=never --network="$net" --cpus "${RK1_CPUS:-6}" \
  --mount "type=bind,src=$src,dst=/usr1/openeuler/src$access" \
  --mount "type=bind,src=$board,dst=/home/openeuler/rk1,readonly" \
  --mount "type=bind,src=$build,dst=/home/openeuler/audit/build" \
  -e PYTHONDONTWRITEBYTECODE=1 -e RK1_TASK="$task" "$image" bash -s <<'CONTAINER'
cd /home/openeuler/audit/build || exit 1
source /opt/buildtools/nativesdk/environment-setup-x86_64-openeulersdk-linux || exit 1
source /usr1/openeuler/src/yocto-poky/oe-init-build-env "$PWD" || exit 1
set -eo pipefail
case "$RK1_TASK" in
    fetch) bitbake --runall=fetch u-boot-rockchip openeuler-image ;;
    uboot) bitbake -c deploy u-boot-rockchip ;;
    dtb|kernel) bitbake -c deploy linux-openeuler-rt ;;
    rootfs) bitbake openeuler-image ;;
    all)
        bitbake -c deploy u-boot-rockchip
        bitbake -c deploy linux-openeuler-rt
        bitbake openeuler-image
        ;;
esac
CONTAINER
