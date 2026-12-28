#!/bin/bash
# race.sh TREE...: 3 programs of 2 threads at a time
cd "$(dirname "$0")"
for T in "$@"; do g++ -std=c++17 -O2 -I$T/src race.cpp -L$T/b -lMB_DDF -Wl,-rpath,$PWD/$T/b -pthread -o $T/race || exit 1; done
one() { S=MB_DDF_RC_$$_$1_$2_$3; MB_DDF_SHM_NAME=/$S timeout 60 $1/race r$2.ini $3 > $1/race-$2-$3.txt 2>&1; rm -f /dev/shm/$S /dev/shm/sem.${S}_sem; }
for k in 64 1024; do for m in stall slow; do echo "-- ring $k KiB"; for T in "$@"; do one $T $k $m & done; wait; for T in "$@"; do printf '%-6s ' $T; cat $T/race-$k-$m.txt; done; done; done
