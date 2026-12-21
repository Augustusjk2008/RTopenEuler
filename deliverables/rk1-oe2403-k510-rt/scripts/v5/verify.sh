#!/usr/bin/env bash
source "$(dirname "$0")/env.sh"
export LC_ALL=C PYTHONDONTWRITEBYTECODE=1
dest=$(realpath -e "${1:?Usage: verify.sh V5_BUNDLE}")
disk=$dest/rockdev/rootfs.img
[[ -f "$disk" && $(stat -c %s "$disk") == 536870912 ]] || fail 'Expected a 512 MiB ext4 image'
e2fsck -fn "$disk"
python3 "$here/verify-images.py" "$dest" "$native" --v5
python3 "$scripts/check.py" "$dest" "$build/conf/rk1-initial.hash"
if [[ -e $dest/SHA256SUMS ]]; then (cd "$dest" && sha256sum --quiet -c SHA256SUMS); fi
