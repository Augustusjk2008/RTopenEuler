#!/bin/bash
# Read-only snapshot. Run on an idle RK1 before and after the standard test.
set -uo pipefail
export LC_ALL=C
errors=0
check() {
    if ! "$@"; then
        printf 'CHECK FAILED %s\n' "$*" >&2
        errors=$((errors+1))
    fi
}
date -Iseconds
uname -a
check test "$(uname -r)" = 5.10.0-openeuler-rk1-v5
check test "$(cat /sys/kernel/realtime)" = 1
check test "$(cat /proc/1/comm)" = systemd
check test -e /run/rk1-root-checked
for unit in systemd-fsck-root.service systemd-remount-fs.service rk1-network.service rk1-cpuidle.service \
            rk1-data.service data.mount rk1-data-ready.service; do
    check systemctl is-active "$unit"
done
check grep -qw 'ro' /proc/cmdline
check grep -Fqw 'cgroup.memory=nokmem' /proc/cmdline
systemctl --failed --no-pager
check findmnt -nr -M / -t ext4 -O rw
check /usr/libexec/rk1-data-ready
findmnt -nr -M /data
journalctl -b -o short-monotonic --no-pager -u systemd-fsck-root -u systemd-remount-fs -u rk1-data -u rk1-cpuidle
check journalctl -b -o short-monotonic --no-pager -t rk1-fsck
check test "$(rk1-rtbench version)" = 1.5.0
check test ! -e /dev/rk1-rtbench
check test ! -d /sys/module/rk1_rtbench
for i in 0 4 6; do
    policy=/sys/devices/system/cpu/cpufreq/policy$i
    max=1608000
    if [[ $i == 0 ]]; then max=1296000; fi
    check test "$(cat "$policy/scaling_max_freq")" = "$max"
    check test "$(cat "$policy/scaling_governor")" = performance
    printf 'policy%s max=%s current=%s kHz\n' "$i" "$(cat "$policy/scaling_max_freq")" "$(cat "$policy/scaling_cur_freq")"
done
for i in {0..7}; do
    check grep -Fxq "ktimers/$i" /proc/[0-9]*/comm
    idle=/sys/devices/system/cpu/cpu$i/cpuidle
    check test "$(cat "$idle/state0/name")" = WFI
    check test "$(cat "$idle/state0/disable")" = 0
    check test "$(cat "$idle/state1/name")" = cpu-sleep
    check test "$(cat "$idle/state1/disable")" = "$((i >= 4))"
    printf 'CPU%s cpu-sleep usage=%s\n' "$i" "$(cat "$idle/state1/usage")"
done
for zone in /sys/class/thermal/thermal_zone*; do
    echo "$(cat "$zone/type") $(cat "$zone/temp") mC"
done
check test "$(basename "$(readlink -f /sys/class/net/eth0/device/of_node)")" = ethernet@fe1c0000
check test "$(cat /sys/class/net/eth0/carrier)" = 1
check test "$(cat /sys/class/net/eth0/speed)" = 1000
check test "$(cat /sys/class/net/eth0/duplex)" = full
echo "carrier_changes=$(cat /sys/class/net/eth0/carrier_changes)"
check ethtool eth0
ip -s link show dev eth0
ethtool -S eth0 || true
found=0
for sensor in /sys/bus/i2c/devices/2-0076/iio:device*; do
    [[ -r $sensor/name && $(<"$sensor/name") == ms5637 ]] || continue
    found=1
    printf 'MS5637 pressure (kPa) '
    check cat "$sensor/in_pressure_input"
    printf 'MS5637 temperature (milli C) '
    check cat "$sensor/in_temp_input"
done
if (( !found )); then echo 'MS5637 not bound at I2C 2-0076. Check assembly and dmesg.' >&2; fi
printf 'Checks failed=%d\n' "$errors"
(( errors == 0 ))
