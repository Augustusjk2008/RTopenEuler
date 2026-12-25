#!/bin/bash
# dbg.sh: load on the checker kernel (lock order, sleeping in atomic context, preemption counters, timer/work/RCU objects, allocator)
cd /data/t/vm; uname -v; cat /proc/cmdline; t0=$SECONDS; mark() { echo "[$((SECONDS - t0)) s] $*"; }
rep() { dmesg | grep -cE 'WARNING: |BUG: |possible (circular|recursive)|inconsistent lock|INFO: (rcu|task|trying)|ODEBUG:|Oops|corrupt'; }
mark "self-tests at boot:"; dmesg | sed -E 's/^\[ *[0-9.]+\] //' | grep -iE "self.?test|static.key|atomic64|crc32.*(pass|test)|alg: " | cut -c1-150 | sort | uniq -c | head -30
echo "crypto algorithms: $(grep -c ^name /proc/crypto), self-test not passed: $(grep selftest /proc/crypto | grep -vc passed); crypto errors: $(dmesg | grep -cE 'alg: .*(fail|mismatch|wrong)')"; mark "reports so far: $(rep)"
S="1.2.1"; export LD_LIBRARY_PATH=/data/t/arm/lib-$S
( cd /data/t/arm; mkdir -p /etc/mb_ddf; printf '[dds]\nshared_memory_mib = 16\n' > /etc/mb_ddf/dds.ini; ./lockstress run 20 lib-1.2.1 lib-1.2.1 10; ./stress wait 10 ); mark "MB_DDF locks and killed programs done, reports: $(rep)"
( cd /data/t/arm; tar -xzf mb_ddf-*.tar.gz; ./mb_ddf-1.2.1-rk1-aarch64/tests/run_tests.sh --func | grep -E "FAIL|RESULT|SUMMARY" ); mark "MB_DDF self-test done, reports: $(rep)"; unset LD_LIBRARY_PATH
mkdir -p io; insmod rk1_rtbench*.ko; ./rk1-rtbench run --out run --scenarios idle,mixed,burst --backends hard,soft,timerfd,rt --periods-us 1000 --seconds 10 --warmup-s 1 --io-dir $PWD/io > rtb.txt 2>&1; echo "rtbench exit $?, cases $(grep -c case_end rtb.txt)"; mark "RTBench load done, reports: $(rep)"
chrt -f 50 timeout 3 taskset -c 2 bash -c 'while :; do :; done'; mark "a real-time thread that ran 3 s without pause; reports: $(rep)"
insmod torture.ko; insmod rcutorture.ko stat_interval=5 onoff_interval=2 onoff_holdoff=1 fwd_progress=0 2>&1; sleep 25; rmmod rcutorture; dmesg | grep -E "rcu-torture:.*(End of test|Call Trace)" | tail -2 | cut -c1-160; mark "RCU torture with CPUs going offline and online, reports: $(rep)"
for t in spin_lock rw_lock mutex_lock rtmutex_lock rwsem_lock percpu_rwsem_lock ww_mutex_lock; do insmod locktorture.ko torture_type=$t stat_interval=2 onoff_interval=2 onoff_holdoff=1; sleep 5; rmmod locktorture; dmesg | grep -oE "[a-z_]+-torture:--- End of test: [A-Z_]+" | tail -1; done; mark "lock torture done, reports: $(rep)"
for c in /sys/devices/system/cpu/cpu[1-9]; do echo 1 > $c/online 2> /dev/null; done
CG=/sys/fs/cgroup/memory; [ -d $CG ] || { CG=/sys/fs/cgroup; echo +memory > $CG/cgroup.subtree_control; }; mkdir -p /root/churn
for i in $(seq 200); do d=$CG/churn$i; mkdir $d; bash -c "echo \$\$ > $d/cgroup.procs; for k in \$(seq 60); do : > /root/churn/$i-\$k; done; for k in \$(seq 20); do exec 3<>/dev/udp/127.0.0.1/9; exec 3>&-; done; ls -R /usr/share/zoneinfo > /dev/null"; rmdir $d; [ $((i % 20)) != 0 ] || { rm -f /root/churn/*; echo 2 > /proc/sys/vm/drop_caches; }; done; rm -rf /root/churn; echo 3 > /proc/sys/vm/drop_caches
mark "200 memory groups created, filled and removed; kernel object memory charged: $(cat $CG/memory.kmem.usage_in_bytes 2> /dev/null); reports: $(rep)"
for m in $(cd /lib/modules/$(uname -r) && find . -name '*.ko*' | sed 's|.*/||; s/\.ko.*//' | grep -v tort | sort); do modprobe $m && modprobe -r $m || echo "$m failed"; done; mark "drivers loaded and unloaded, reports: $(rep)"
grep -E "lock-classes|direct dependencies|debug_locks|max bfs" /proc/lockdep_stats; dmesg | grep -E 'WARNING: |BUG: |possible (circular|recursive)|inconsistent lock|INFO: (rcu|task|trying)|ODEBUG:|Oops' | head -20
grep -q "debug_locks: *1" /proc/lockdep_stats && [ "$(rep)" = 0 ]
