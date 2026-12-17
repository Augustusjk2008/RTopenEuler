#!/usr/bin/env bash
source "$(dirname "$0")/common.sh"
export LC_ALL=C PYTHONDONTWRITEBYTECODE=1
dest=$(realpath -e "${1:?Usage: verify.sh BUNDLE_DIRECTORY}")
disk=$dest/rockdev/rootfs.img
[[ -f "$disk" && $(stat -c %s "$disk") == 536870912 ]] || fail "Expected a 512 MiB ext4 file"
e2fsck -fn "$disk"
python3 "$here/verify-images.py" "$dest" "$native"
python3 "$here/check-rootfs.py" "$dest/input/rootfs" "$disk" "$build/conf/rk1-initial.hash"
