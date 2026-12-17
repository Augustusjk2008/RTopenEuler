#!/usr/bin/env bash
# Each case runs in a new network namespace using the host iproute2.
set -euo pipefail
service=$(realpath "${1:-$(dirname "$0")/../yocto/meta-rk3588-fc/recipes-connectivity/rk1-ssh/rk1-network}")
test -f "$service"
for scenario in first swapped single absent unrelated duplicate; do
    unshare -Urnm -- bash -eu -s "$service" "$scenario" <<'TEST'
service=$1
scenario=$2
mount -t sysfs sysfs /sys
test "$(ls /sys/class/net)" = lo
dir=$(mktemp -d)
trap 'rm -rf "$dir"' EXIT
cat > "$dir/readlink" <<'STUB'
#!/bin/sh
p=${2%/device/of_node}
case "$(cat "$p/address")" in
    52:54:00:aa:00:11|52:54:00:aa:00:12) echo /mock/ethernet@fe1c0000 ;;
    52:54:00:aa:00:10) echo /mock/ethernet@fe1b0000 ;;
    *) exit 1 ;;
esac
STUB
chmod +x "$dir/readlink"
nic() { ip link add "$1" address "52:54:00:aa:00:$2" type dummy; }
case "$scenario" in
    first) nic eth0 11; nic eth1 10 ;;
    swapped) nic eth0 10; nic eth1 11 ;;
    single) nic eth2 11 ;;
    absent) nic eth0 10 ;;
    unrelated) nic eth0 13; nic eth1 11 ;;
    duplicate) nic eth0 11; nic eth1 12 ;;
esac
before=$(ip -o link show)
start() { PATH="$dir:$PATH" sh "$service" start; }
case "$scenario" in
    absent|unrelated|duplicate)
        if start; then exit 1; fi
        test "$before" = "$(ip -o link show)"
        test -z "$(ip -o -4 address show)"
        test -z "$(ip -4 route show)" ;;
    *)
        start
        start
        test "$(cat /sys/class/net/eth0/address)" = 52:54:00:aa:00:11
        test "$(ip -o -4 address show | awk '{print $2,$4}')" = 'eth0 192.168.137.100/24'
        test "$(ip -4 route show default | cut -d' ' -f1-5)" = 'default via 192.168.137.1 dev eth0'
        if [ "$scenario" != single ]; then
            test "$(cat /sys/class/net/eth1/address)" = 52:54:00:aa:00:10
            test "$(cat /sys/class/net/eth1/operstate)" = down
            test -z "$(ip -o address show dev eth1)"
        fi
        test ! -e /sys/class/net/rk1park ;;
esac
echo "PASS $scenario"
TEST
done
