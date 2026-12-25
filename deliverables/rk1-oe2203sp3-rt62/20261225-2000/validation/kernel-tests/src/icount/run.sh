#!/bin/bash
# run.sh LABEL IMAGE PROGRAM CPUS [APPEND]: boots IMAGE with PROGRAM as the only process, one instruction = 1 ns; writes LABEL.txt
cd "$(dirname "$(realpath "$0")")"; d=$(mktemp -d); mkdir -p $d/proc $d/dev; install -m 755 "$3" $d/icnt
(cd $d && find . | cpio -o -H newc 2>/dev/null | gzip -1) > $1.cpio.gz; rm -r $d
timeout ${T:-170} qemu-system-aarch64 -nodefaults -machine virt,gic-version=3,virtualization=on -cpu cortex-a76 -smp $4 -m 512 -display none -serial stdio -no-reboot \
  -icount shift=0 -kernel "$2" -initrd $1.cpio.gz -append "console=ttyAMA0 rdinit=/icnt panic=-1 quiet cpufreq.default_governor=performance cgroup.memory=nokmem $5" < /dev/null > $1.raw 2>&1
rc=$?; tr -d '\r' < $1.raw | sed -n '/^ICNT/,$p' > $1.txt; rm -f $1.cpio.gz; echo "== $1 (qemu exit $rc)"; cat $1.txt
