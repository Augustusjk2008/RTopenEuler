#!/bin/bash
# rtbox.sh COMMAND...: run a host build as root with real-time priorities, in a container without network.
# Uses the PC's own compiler libraries (libtsan, libasan, ...), read-only.
R=$REPO; L=/usr/lib/x86_64-linux-gnu
m=(); for l in libtsan.so.2 libasan.so.8 libubsan.so.1 libstdc++.so.6; do m+=(-v "$(realpath $L/$l):$L/$l:ro"); done
exec docker run --rm --network none --cap-add SYS_NICE --cap-add SYS_PTRACE --security-opt seccomp=unconfined \
  --ulimit rtprio=99 --shm-size 1g --cpus 6 -e TSAN_OPTIONS -e ASAN_OPTIONS "${m[@]}" -v "$R:$R:ro" -v "$PWD:$PWD" -w "$PWD" ubuntu:24.04 "$@"
