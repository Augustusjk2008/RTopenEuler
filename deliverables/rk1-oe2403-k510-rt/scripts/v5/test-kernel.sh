#!/usr/bin/env bash
# Exercise the shipped RK1 Image and probe, on a virtual GIC and eight A76s.
# virt has neither Rockchip SiP firmware nor an RK UART. Collect guest output
# from a temporary file-backed RAM device. No host block device is attached.
set -euo pipefail
umask 077
export LC_ALL=C PYTHONDONTWRITEBYTECODE=1
base=$(cd "$(dirname "$0")" && pwd)
bundle=$(realpath -e "${1:?Usage: test-kernel.sh V5_BUNDLE LOG_DIRECTORY}")
mkdir -p "${2:?Missing log directory}"
logs=$(realpath -e "$2")
work=$(mktemp -d /tmp/rk1-kernel.XXXXXXXX)
trap 'rm -rf "$work"' EXIT
mkdir -p "$work/min"/{proc,sys,dev,tmp,bin,data}
cd "$work/min"
tar -xzf "$bundle/input/rootfs.tar.gz" ./bin/busybox.nosuid ./lib/ld-linux-aarch64.so.1 \
    ./lib64/{ld-linux-aarch64.so.1,libc.so.6,libcrypt.so.1,libgcc_s.so.1,libm.so.6} \
    ./usr/lib64/{libstdc++.so.6,libstdc++.so.6.0.30,libtirpc.so.3,libtirpc.so.3.0.0}
cp "$bundle/runtime/"{rk1-rtbench,rk1_rtbench-v5.ko} bin/
for app in sh mount grep insmod rmmod uname awk cat poweroff dmesg ip tar gzip base64; do
    ln -s busybox.nosuid bin/"$app"
done
cat >init <<'INIT'
#!/bin/sh
export PATH=/bin
exec >/progress 2>&1
printf 'RK1-%s\n' started
mount -t proc proc /proc
mount -t sysfs sys /sys
mount -t devtmpfs dev /dev
mount -t tmpfs -o size=768m tmpfs /data
ip link set lo up
uname -a
cat /sys/devices/system/cpu/online
grep -h '^ktimers/' /proc/[0-9]*/comm
insmod /bin/rk1_rtbench-v5.ko
if [ -c /dev/rk1-rtbench ]; then
    echo 'Probe loaded'
    ulimit -l unlimited
    rk1-rtbench run --out /data/virtual --run-id qemu-standard --label QEMU-virtual-only \
        --scenarios idle,idle-nodeep,cpu,memory,sched,udp,disk,mixed,burst \
        --backends hard,soft,rt --periods-us 1000 --seconds 30 --repeats 1 --cpus all --load-cpus auto \
        --warmup-s 2 --warmup-ms 1000 --priority 80 --soft-priority 80 --memory-mib 8 \
        --io-dir /data/rk1-rtbench/io | awk -F'"' '
            $4=="case_start" {printf "start %s %s\n",$12,$16; fflush()}
            $4=="case_end" {printf "end %s\n",$12; fflush()}'
    rmmod rk1_rtbench && echo 'Probe unloaded'
    dmesg >/data/virtual/dmesg.log
    # Each 4 KiB tmpfs page is self-identifying even if not contiguous.
    tar -cf - -C /data virtual | gzip -1 | base64 | awk '
        function frame(text) {printf "RK1-RTB-%08d|%-4078s\n",n++,text}
        {b=b $0; if (length(b)>=4078) {frame(substr(b,1,4078)); b=substr(b,4079)}}
        END {if (length(b)) frame(b)}' >/frames
fi
printf 'RK1-%s\n' finished
poweroff -f
INIT
chmod 755 init
find . -print0 | cpio --quiet -0 -o -H newc --owner=0:0 > "$work/ramfs"
cd "$work"
sha256sum "$bundle/base/Image" "$bundle/runtime/"{rk1-rtbench,rk1_rtbench-v5.ko}
echo "QEMU logs $logs"
timeout 2400 qemu-system-aarch64 -machine virt,gic-version=3,memory-backend=mem -cpu cortex-a76 -smp 8 -m 1536 \
    -object memory-backend-file,id=mem,share=on,size=1536M,mem-path="$work/ram" -accel tcg,thread=multi \
    -display none -nodefaults -no-reboot -kernel "$bundle/base/Image" -initrd ramfs \
    -append 'rdinit=/init initcall_blacklist=rockchip_drm_init,system_heap_create ro cgroup.memory=nokmem random.trust_cpu=on panic=1'
python3 "$base/read-kernel-test.py" "$work/ram" "$logs"
