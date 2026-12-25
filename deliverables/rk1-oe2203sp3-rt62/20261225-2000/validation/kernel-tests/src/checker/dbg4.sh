#!/bin/bash
# dbg4.sh: the last steps of dbg.sh on a freshly booted checker kernel: memory groups, drivers, lockdep summary. In run 3 the ww_mutex
# test of locktorture ended in a lockdep warning ("Nested lock was not taken") and a BUG in rtmutex.c: in this 5.10 tree the test
# calls ww_acquire_fini() on a local acquire context before it unlocks, so the held locks point to a context that no longer
# exists. The other six lock types had passed.
cd /data/t/vm; uname -v; cat /proc/cmdline; t0=$SECONDS; mark() { echo "[$((SECONDS - t0)) s] $*"; }
rep() { dmesg | grep -cE 'WARNING: |BUG: |possible (circular|recursive)|inconsistent lock|INFO: (rcu|task|trying)|ODEBUG:|Oops|corrupt'; }
mark "self-tests at boot:"; dmesg | sed -E 's/^\[ *[0-9.]+\] //' | grep -iE "self.?test|static.key|atomic64|crc32.*(pass|test)|alg: " | cut -c1-150 | sort | uniq -c | head -30
echo "crypto algorithms: $(grep -c ^name /proc/crypto), self-test not passed: $(grep selftest /proc/crypto | grep -vc passed); crypto errors: $(dmesg | grep -cE 'alg: .*(fail|mismatch|wrong)')"; mark "reports so far: $(rep)"
for c in /sys/devices/system/cpu/cpu[1-9]; do echo 1 > $c/online 2> /dev/null; done
CG=/sys/fs/cgroup/memory; [ -d $CG ] || { CG=/sys/fs/cgroup; echo +memory > $CG/cgroup.subtree_control; }; mkdir -p /root/churn
for i in $(seq 200); do d=$CG/churn$i; mkdir $d; bash -c "echo \$\$ > $d/cgroup.procs; for k in \$(seq 60); do : > /root/churn/$i-\$k; done; for k in \$(seq 20); do exec 3<>/dev/udp/127.0.0.1/9; exec 3>&-; done; ls -R /usr/share/zoneinfo > /dev/null"; rmdir $d; [ $((i % 20)) != 0 ] || { rm -f /root/churn/*; echo 2 > /proc/sys/vm/drop_caches; }; done; rm -rf /root/churn; echo 3 > /proc/sys/vm/drop_caches
mark "200 memory groups created, filled and removed; kernel object memory charged: $(cat $CG/memory.kmem.usage_in_bytes 2> /dev/null); reports: $(rep)"
for m in $(cd /lib/modules/$(uname -r) && find . -name '*.ko*' | sed 's|.*/||; s/\.ko.*//' | grep -v tort | sort); do modprobe $m && modprobe -r $m || echo "$m failed"; done; mark "drivers loaded and unloaded, reports: $(rep)"
grep -E "lock-classes|direct dependencies|debug_locks|max bfs" /proc/lockdep_stats; dmesg | grep -E 'WARNING: |BUG: |possible (circular|recursive)|inconsistent lock|INFO: (rcu|task|trying)|ODEBUG:|Oops' | head -20
grep -q "debug_locks: *1" /proc/lockdep_stats && [ "$(rep)" = 0 ]
