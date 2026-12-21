#!/usr/bin/env bash
source "$(dirname "$0")/env.sh"
export LC_ALL=C PYTHONDONTWRITEBYTECODE=1
dest=$(realpath -e "${1:?Usage: test.sh V5_BUNDLE}")
kernel=${RK1_QEMU_KERNEL:-"$old/build/build-qemu-aarch64-5.10-rt-xdma-mock/tmp/deploy/images/qemu-aarch64/Image"}
test -s "$kernel" || fail 'Set RK1_QEMU_KERNEL to a virtio-enabled ARM64 kernel'
mkdir -p "$work/logs"
log=$(mktemp -d "$work/logs/guest.XXXXXXXX")
echo "Logs $log"
"$scripts/verify.sh" "$dest"
python3 "$board/yocto/meta-rk3588-fc/recipes-core/rk1-v5/files/cpuidle-test.py" >"$log/cpuidle.json"
"$here/test-network.sh" > "$log/network.log" 2>&1
sha256sum "$kernel"
unshare -Urn -- python3 -u "$scripts/test-guest.py" "$kernel" "$dest" "$log" | tee "$log/checks.log"
(cd "$dest" && sha256sum --quiet -c SHA256SUMS)
echo 'PASS packaged files unchanged'
