#!/usr/bin/env bash
set -euo pipefail
if [[ $# != 3 || ! $2 =~ ^[0-9a-f]{64}$ ]]; then
    echo 'Usage: collect.sh snapshot|idle|loaded verified-image-sha256 new-output-directory' >&2
    exit 2
fi
mode=$1
digest=$2
out=$3
case "$mode" in snapshot|idle|loaded) ;; *) exit 2 ;; esac
[[ $(tr -d '\0' </proc/device-tree/model) == 'RK3588 EVB7 RK1 openEuler' ]]
[[ $(uname -r) == '5.10.0-rk1-rt62' && $(cat /sys/kernel/realtime) == 1 ]]
mkdir -- "$out"
out=$(realpath "$out")
sample() {
    date -Ins
    cat /proc/uptime /sys/devices/system/cpu/online
    grep -E '^(MemAvailable|MemTotal):' /proc/meminfo
    for f in /sys/class/thermal/thermal_zone*/temp /sys/devices/system/cpu/cpufreq/policy*/scaling_{governor,cur_freq}; do
        if [[ -r $f ]]; then echo "$f $(cat "$f")"; fi
    done
}
printf '%s\n' "$digest" >"$out/verified-image.sha256"
{
    date -Ins
    tr -d '\0' </proc/device-tree/model
    echo
    uname -a
    cat /etc/os-release /proc/cmdline /sys/kernel/realtime
    findmnt /
    findmnt /boot
    lsblk -b -o NAME,SIZE,FSTYPE,LABEL,UUID,PARTUUID,MOUNTPOINT
    df -B1 / /boot
    systemctl list-units --type=service --state=running --no-pager
    systemctl --failed --no-pager
    systemd-analyze time || true
    ip -br address
    if command -v lsusb >/dev/null; then lsusb -t; fi
    sha256sum /boot/Image /boot/initrd.img /boot/rk3588-evb7-openEuler.dtb /boot/extlinux/extlinux.conf
    sample
} >"$out/system.txt"
zcat /proc/config.gz >"$out/kernel.config"
cat /proc/interrupts >"$out/irq-before.txt"
journalctl -b -k --no-pager >"$out/kernel-journal.txt"
if [[ $mode == snapshot ]]; then exit 0; fi
duration=30m
if [[ $mode == loaded ]]; then duration=2h; fi
cpus=$(cat /sys/devices/system/cpu/online)
command -v cyclictest >/dev/null
args=(--policy=fifo --priority=80 --interval=1000 --mlockall "--affinity=$cpus" --threads
      "--duration=$duration" --default-system --quiet --histogram=10000
      "--histfile=$out/histogram.txt" "--json=$out/cyclictest.json")
printf '%q ' cyclictest "${args[@]}" >"$out/command.txt"
printf '\n' >>"$out/command.txt"
(while :; do sample; sleep 60; done) >"$out/thermal-frequency.txt" &
monitor=$!
trap 'kill "$monitor" 2>/dev/null || true; wait "$monitor" 2>/dev/null || true' EXIT
cyclictest "${args[@]}" >"$out/cyclictest.stdout" 2>"$out/cyclictest.stderr"
cat /proc/interrupts >"$out/irq-after.txt"
