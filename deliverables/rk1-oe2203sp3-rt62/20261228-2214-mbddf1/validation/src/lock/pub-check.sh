#!/bin/bash
# publish() of a SCHED_FIFO 80 thread on CPU 0 while an ordinary process on CPU 1 publishes 4 KiB messages to the same topic without pause and a SCHED_FIFO 50 task keeps CPU 1 busy for 100 ms of every 300 ms
cd "$(dirname "$0")"; mkdir -p /etc/mb_ddf; printf '[dds]\nshared_memory_mib = 16\n' > /etc/mb_ddf/dds.ini
clean() { rm -f /dev/shm/*MB_DDF* /tmp/_MB_DDF*; }; clean; sed -n 2p "$0"
for i in 1 2 3; do for v in 1.2.0 1.2.2; do export LD_LIBRARY_PATH=$PWD/lib-$v MB_DDF_SHM_NAME=/MB_DDF_PT_$v; ./pubtime low 6 0 > /dev/null 2>&1 & l=$!; ./pubtime hog 6 100 300 > /dev/null 2>&1 & h=$!; sleep 1; ./pubtime high 2000 "MB_DDF $v" 2>&1 | grep "p50"; wait $l $h; clean; done; done
