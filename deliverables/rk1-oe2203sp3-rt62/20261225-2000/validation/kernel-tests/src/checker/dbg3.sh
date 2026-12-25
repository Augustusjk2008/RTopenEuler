#!/bin/bash
# dbg3.sh: the steps of dbg2.sh after RCU torture, on the checker kernel. rcutorture of this 5.10-rt tree nests its readers in ways
# that are invalid on PREEMPT_RT (bottom halves disabled with preemption off; rcutorture_extend_mask() has no PREEMPT_RT case),
# which ended run 2 with a panic in the torture thread. Lock torture with
# CPUs going offline and online, memory groups, drivers, then the lockdep summary.
cd /data/t/vm; uname -v; cat /proc/cmdline; t0=$SECONDS; mark() { echo "[$((SECONDS - t0)) s] $*"; }
rep() { dmesg | grep -cE 'WARNING: |BUG: |possible (circular|recursive)|inconsistent lock|INFO: (rcu|task|trying)|ODEBUG:|Oops|corrupt'; }
mark "self-tests at boot:"; dmesg | sed -E 's/^\[ *[0-9.]+\] //' | grep -iE "self.?test|static.key|atomic64|crc32.*(pass|test)|alg: " | cut -c1-150 | sort | uniq -c | head -30
echo "crypto algorithms: $(grep -c ^name /proc/crypto), self-test not passed: $(grep selftest /proc/crypto | grep -vc passed); crypto errors: $(dmesg | grep -cE 'alg: .*(fail|mismatch|wrong)')"; mark "reports so far: $(rep)"
insmod torture.ko; for t in spin_lock rw_lock mutex_lock rtmutex_lock rwsem_lock percpu_rwsem_lock ww_mutex_lock; do insmod locktorture.ko torture_type=$t stat_interval=2 onoff_interval=2 onoff_holdoff=1; sleep 5; rmmod locktorture; dmesg | grep -oE "[a-z_]+-torture:--- End of test: [A-Z_]+" | tail -1; done; mark "lock torture done, reports: $(rep)"
for c in /sys/devices/system/cpu/cpu[1-9]; do echo 1 > $c/online 2> /dev/null; done
CG=/sys/fs/cgroup/memory; [ -d $CG ] || { CG=/sys/fs/cgroup; echo +memory > $CG/cgroup.subtree_control; }; mkdir -p /root/churn
for i in $(seq 200); do d=$CG/churn$i; mkdir $d; bash -c "echo \$\$ > $d/cgroup.procs; for k in \$(seq 60); do : > /root/churn/$i-\$k; done; for k in \$(seq 20); do exec 3<>/dev/udp/127.0.0.1/9; exec 3>&-; done; ls -R /usr/share/zoneinfo > /dev/null"; rmdir $d; [ $((i % 20)) != 0 ] || { rm -f /root/churn/*; echo 2 > /proc/sys/vm/drop_caches; }; done; rm -rf /root/churn; echo 3 > /proc/sys/vm/drop_caches
mark "200 memory groups created, filled and removed; kernel object memory charged: $(cat $CG/memory.kmem.usage_in_bytes 2> /dev/null); reports: $(rep)"
for m in $(cd /lib/modules/$(uname -r) && find . -name '*.ko*' | sed 's|.*/||; s/\.ko.*//' | grep -v tort | sort); do modprobe $m && modprobe -r $m || echo "$m failed"; done; mark "drivers loaded and unloaded, reports: $(rep)"
grep -E "lock-classes|direct dependencies|debug_locks|max bfs" /proc/lockdep_stats; dmesg | grep -E 'WARNING: |BUG: |possible (circular|recursive)|inconsistent lock|INFO: (rcu|task|trying)|ODEBUG:|Oops' | head -20
grep -q "debug_locks: *1" /proc/lockdep_stats && [ "$(rep)" = 0 ]
