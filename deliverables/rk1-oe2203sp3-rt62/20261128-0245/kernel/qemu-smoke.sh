#!/usr/bin/env bash
# QEMU virt only. Arguments are kernel Image, work directory and cross gcc.
set -euo pipefail
image=$(realpath "$1")
work=$(realpath -m "$2")
gcc=$3
self=$(cd "$(dirname "$0")" && pwd -P)
mkdir -p "$work"
"$gcc" -static -O2 -s "$self/qemu-smoke.c" -o "$work/init"
# newc supports deterministic ownership and device nodes without host privileges.
python3 - "$work" <<'PY'
from pathlib import Path
import sys
w = Path(sys.argv[1])
out = bytearray()
def add(name, mode, data=b'', major=0, minor=0):
    path = name.encode() + b'\0'
    fields = [len(out)+1, mode, 0, 0, 1, 0, len(data), 0, 0, major, minor, len(path), 0]
    out.extend(b'070701' + ''.join(f'{v:08x}' for v in fields).encode() + path)
    out.extend(b'\0' * (-len(out) % 4))
    out.extend(data)
    out.extend(b'\0' * (-len(out) % 4))
add('dev', 0o40755)
add('sys', 0o40755)
add('dev/console', 0o20600, major=5, minor=1)
add('init', 0o100755, (w/'init').read_bytes())
add('TRAILER!!!', 0)
(w/'init.cpio').write_bytes(out)
PY
timeout 90 qemu-system-aarch64 -nodefaults -machine virt,gic-version=3,virtualization=on -cpu cortex-a72 \
    -smp 2 -m 1024 -nographic -monitor none -serial stdio -no-reboot \
    -kernel "$image" -initrd "$work/init.cpio" \
    -append 'console=ttyAMA0 earlycon=pl011,0x09000000 rdinit=/init panic=-1' \
    > "$work/serial.log" 2>&1
grep -Fq 'RK1-QEMU-RT-PASS' "$work/serial.log"
! grep -Eq 'Kernel panic|BUG:|WARNING: CPU:' "$work/serial.log"
