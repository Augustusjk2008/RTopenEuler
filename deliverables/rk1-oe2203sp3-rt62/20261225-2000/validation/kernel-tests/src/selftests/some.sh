#!/bin/bash
# some.sh: only the self-tests that failed or ran out of time on the kernel of 20261225-2000, with the same settings as run.sh
cd "$(dirname "$0")"; mkdir -p out; uname -v; cat /proc/cmdline; t=$SECONDS
one() { local n=${1//\//.}; ( cd bin/$(dirname $1); LD_LIBRARY_PATH=. timeout 60 ./$(basename $1) ${@:2} ) > out/$n.txt 2>&1; echo "$1 $?"; }
for f in filesystems/dnotify_test ipc/msgque mincore/mincore_selftest pidfd/pidfd_test ptrace/vmaccess rseq/basic_percpu_ops_test timers/nsleep-lat timers/set-timer-lat vm/map_hugetlb vm/on-fault-limit; do one $f; done
echo "=== $((SECONDS - t)) s"; cd out; for f in *; do echo "=== $f"; tail -n 15 "$f" | cut -c1-200; done
