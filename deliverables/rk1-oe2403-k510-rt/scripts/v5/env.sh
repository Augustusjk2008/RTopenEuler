# shellcheck shell=bash
# Source from the V5 entry points. Always keep V4 build and credentials private.
set -euo pipefail
umask 077
scripts=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
repo=$(realpath "$scripts/../../../..")
parent=$(dirname "$repo")
export RK1_WORK=${RK1_WORK:-"$repo/tmp/rk1-v5"}
old=${RK1_OEE:-"$parent/openeuler/oee-24.03-lts"}
export RK1_SRC=${RK1_SRC:-"$old/src"}
source "$scripts/../common.sh"
seed=$(realpath -m "${RK1_SEED:-$parent/RTopenEuler-work/build/rk1-v4}")
build=$work/build
deploy=$build/tmp/deploy/images/rk3588-fc
target=$build/tmp/work/rk3588_fc-openeuler-linux
native=$target/openeuler-image/1.0-r0/recipe-sysroot-native/usr/bin
mode=offline
[[ "$work" != "$seed" && "$build" != "$seed" && ! -L "$build" ]] || fail "Use a fresh V5 work directory"
