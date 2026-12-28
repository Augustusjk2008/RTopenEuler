#!/bin/bash
# the "wait" stress test started many times for 1 s: the old test program (heartbeats start at 0) and the corrected one
cd "$(dirname "$0")"; rm -f /dev/shm/*MB_DDF* /tmp/_MB_DDF*; bad=0
printf '[dds]\nshared_memory_mib = 16\n' > dds.ini; mkdir -p /etc/mb_ddf; cp dds.ini /etc/mb_ddf/dds.ini
many() { local prog=$1 v=$2 n=$3 s=0 t; for i in $(seq $n); do export MB_DDF_SHM_NAME=/MB_DDF_SC_$i; t=$SECONDS; o=$(LD_LIBRARY_PATH=lib-$v timeout 60 ./$prog wait 1 2>/dev/null | grep -a "killed"); case $o in OK*) ;; *) s=$((s + 1)); [ $s -gt 2 ] || echo "  $o ($((SECONDS - t)) s)";; esac; rm -f /dev/shm/*MB_DDF_SC_*; done; echo "$prog, library $v: $n runs, $s STUCK"; last=$s; }
many stress-old 1.2.0 25; many stress-old 1.2.2 25; many stress-new 1.2.0 25; many stress-new 1.2.2 50; bad=$last
for i in 1 2 3; do export MB_DDF_SHM_NAME=/MB_DDF_SC_L$i; LD_LIBRARY_PATH=lib-1.2.2 ./stress-new wait 20 || bad=1; rm -f /dev/shm/*MB_DDF_SC_*; done
exit $bad
