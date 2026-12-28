#!/bin/bash
# run.sh TREE: builds poll0.cpp against TREE/b and runs it with both ring sizes
cd "$(dirname "$0")"; T=$1; L=$T/b
g++ -std=c++17 -O2 -I$T/src poll0.cpp -L$L -lMB_DDF -Wl,-rpath,$PWD/$L -pthread -o $T/poll0 || exit 1
one() { S=MB_DDF_P0_$$_$1; { echo "== $T, ring $1 KiB"; MB_DDF_SHM_NAME=/$S timeout 120 $T/poll0 r$1.ini; } > $T/poll0-$1.txt 2>&1; rm -f /dev/shm/$S /dev/shm/sem.${S}_sem; }
one 64 & one 1024 & wait; cat $T/poll0-64.txt $T/poll0-1024.txt
