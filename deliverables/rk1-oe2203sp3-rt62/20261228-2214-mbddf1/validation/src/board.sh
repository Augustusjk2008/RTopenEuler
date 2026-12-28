#!/bin/bash
# board.sh [NN...]: the checks of the MB_DDF 1.2.2 bundle on RK1 or its image in QEMU, as root, in the folder made by build-arm.sh.
# Output of step NN-name after a line "##### NN-name"; ends with the number of failed steps.
cd "$(dirname "$(realpath "$0")")" || exit 1; T=$PWD N=mb_ddf-1.2.2-rk1-aarch64 D=/data; ONLY=" $* "; failed=0
step() { [[ $ONLY == "  " || $ONLY == *" ${1%%-*} "* ]] || return 0; local t=$SECONDS rc; echo "##### $1"; "$1" 2>&1 | sed 's/\x1b\[[0-9;]*m//g'; rc=${PIPESTATUS[0]}; echo "[exit $rc, $((SECONDS - t)) s]"; [ $rc = 0 ] || failed=$((failed + 1)); cd $T; }
clean() { rm -f /dev/shm/*MB_DDF* /tmp/_MB_DDF*; }
new() { LD_LIBRARY_PATH=$T/lib-1.2.2 "$@"; }
00-unpack() { sha256sum $N.tar.gz; tar -xzf $N.tar.gz -C $D && ls -l $D/$N $D/$N/lib $D/$N/tests && uname -a && nproc && cat /proc/cmdline /proc/sys/kernel/sched_rt_runtime_us; }
01-full() { cd $D/$N && ./tests/run_tests.sh --deep-sleep-pass always; }
02-table-func() { cd $D/$N && MB_DDF_CRC32=table ./tests/run_tests.sh --func; }
03-install() { cd $D/$N && ./install.sh && cat /etc/ld.so.conf.d/mb_ddf.conf && ls -l /usr/local/lib64/libMB_DDF*; }
04-installed-func() { cd $D/$N && ./tests/run_tests.sh --installed --func; }
05-hello() { clean; mkdir -p /tmp/h && cp hello_mbddf hello-direct /tmp/h && cd /tmp/h; ./hello_mbddf sub > sub.txt 2>&1 & local p=$!; sleep 4; cd /tmp/h; ./hello-direct pub 5; MB_DDF_CRC32=table ./hello_mbddf pub 3; sleep 2; kill $p; wait $p; cat sub.txt; clean; test "$(grep -c received: sub.txt)" = 8; }
06-nonroot-func() { chmod -R a+rX $D/$N; cd /tmp && runuser -u nobody -- $D/$N/tests/run_tests.sh --func; }
07-uninstall() { cd $D/$N && ./uninstall.sh; ldconfig -p | grep -c MB_DDF; ls -A /dev/shm; ! ldconfig -p | grep -q MB_DDF; }
08-publish-time() {
  echo "publish() of a SCHED_FIFO 80 thread on CPU 0 while an ordinary process on CPU 1 publishes 4 KiB messages to the same topic and a SCHED_FIFO 50 task runs on CPU 1 for 5 ms of every 20 ms"
  for i in 1 2 3; do for v in 1.2.0 1.2.2; do export LD_LIBRARY_PATH=$T/lib-$v MB_DDF_SHM_NAME=/MB_DDF_PT_$v; ./pubtime low 6 > /dev/null 2>&1 & local l=$!; ./pubtime hog 6 > /dev/null 2>&1 & local h=$!; sleep 1; ./pubtime high 2000 "MB_DDF $v" 2>&1 | grep -v INFO; wait $l $h; clean; done; done; unset LD_LIBRARY_PATH MB_DDF_SHM_NAME; }
09-lock-stress() { local rc=0
  echo "1.2.2:"; new ./lockstress run 20 lib-1.2.2 lib-1.2.2 5 || rc=1; echo "1.2.2 and 1.2.0 mixed, memory created by 1.2.2:"; new ./lockstress run 15 lib-1.2.2 lib-1.2.0 5 || rc=1
  echo "mixed, memory created by 1.2.0:"; new ./lockstress run 15 lib-1.2.0 lib-1.2.2 5 || rc=1; echo "1.2.0:"; new ./lockstress run 10 lib-1.2.0 lib-1.2.0 5 || rc=1; return $rc; }
10-killed-programs() { new ./stress wait 20 || return 1; for s in KILL TERM; do export MB_DDF_SHM_NAME=/MB_DDF_KW_$$; echo "new segment: $(new ./killwait run 20)"; for i in 1 2 3; do LD_LIBRARY_PATH=$T/lib-1.2.2 ./killwait victim > /dev/null 2>&1 & local p=$!; sleep 1.5; kill -$s $p; wait $p 2> /dev/null; done; echo "after 3 waiting subscribers ended by SIG$s: $(new ./killwait run 20)"; unset MB_DDF_SHM_NAME; clean; done
  for m in unsub shared reuse cancel; do new ./unsub $m 2>&1; done; }
11-log-stress-and-exit() { local rc=0; new ./stress log 12 || rc=1; new ./stress log 12 nodirect || rc=1; for m in plain nodds rtbusy; do export MB_DDF_SHM_NAME=/MB_DDF_EXIT_$m; local bad=0 short=0; for i in $(seq 12); do new timeout 30 ./exitlog $m > e.$m.txt 2>&1 || bad=$((bad + 1)); [ "$(grep -c 'last line' e.$m.txt)" = 100 ] || short=$((short + 1)); clean; done; echo "exit $m: 12 runs, $bad with an error, $short with lines missing"; [ $bad$short = 00 ] || rc=1; done; unset MB_DDF_SHM_NAME; return $rc; }
12-programs-built-with-1.2.0() { echo "self-test built with 1.2.0 (24 tests), 1.2.2 library; only the check of the version number may fail:"; MBDDF_INSTALLED_LIBDIR=$T/lib-1.2.2 ./old/tests/run_tests.sh --installed --func; test $? = 1; }
13-kernel-without-pi() { echo "the functional self-test of the bundle as root while every priority-inheritance futex call returns ENOSYS;"; echo "the locks then work without priority inheritance, as in 1.2.0: only test 25, which checks it with real-time priorities, may fail"
  ./nopi $D/$N/tests/run_tests.sh --func > nopi.txt 2>&1; echo "warnings \"priority inheritance unsupported\": $(grep -c 'priority inheritance unsupported' nopi.txt)"; grep -A1 -E "FAIL " nopi.txt | grep -v '^--'; grep -E "^RESULT" nopi.txt; [ "$(sed 's/\x1b\[[0-9;]*m//g' nopi.txt | grep -oE '^\[[0-9]+\] FAIL')" = "[25] FAIL" ]; }
14-throughput() { for v in 1.2.0 1.2.2; do LD_LIBRARY_PATH=$T/lib-$v ./contend 1; LD_LIBRARY_PATH=$T/lib-$v ./contend 1 1000 | sed "s/$/  (1000 per second and publisher)/"; done; }
16-reading-in-order() { echo "poll(..., false) that returns 0 while newer messages are unread (poll0.cpp: ring 64 KiB); a slow reader behind a writer that pauses (stall) or never pauses (slow) (race.cpp)"; local v k m
  for v in 1.2.0 1.2.2; do export LD_LIBRARY_PATH=$T/lib-$v; echo "== $v"; MB_DDF_SHM_NAME=/P0_$v timeout 300 ./poll0 r64.ini; for k in 64 1024; do for m in stall slow; do printf "ring $k KiB: "; MB_DDF_SHM_NAME=/P1_$v$k$m timeout 60 ./race r$k.ini $m; done; done; rm -f /dev/shm/P0_* /dev/shm/P1_* /dev/shm/sem.P0_* /dev/shm/sem.P1_*; done; unset LD_LIBRARY_PATH; }
15-kernel-log() { ls -A /dev/shm; ! dmesg | grep -iE 'BUG:|WARNING: |Oops|hung task|rcu.*stall|segfault' && echo "no kernel errors"; }
clean; mkdir -p /etc/mb_ddf
for s in 00-unpack 01-full 02-table-func 03-install 04-installed-func 05-hello 06-nonroot-func 07-uninstall; do step $s; done
printf '[dds]\nshared_memory_mib = 16\n' > /etc/mb_ddf/dds.ini
for s in 08-publish-time 09-lock-stress 10-killed-programs 11-log-stress-and-exit; do step $s; done; rm -f /etc/mb_ddf/dds.ini
for s in 12-programs-built-with-1.2.0 13-kernel-without-pi 14-throughput 16-reading-in-order 15-kernel-log; do step $s; done
echo "##### end: $failed step(s) failed"; exit $failed
