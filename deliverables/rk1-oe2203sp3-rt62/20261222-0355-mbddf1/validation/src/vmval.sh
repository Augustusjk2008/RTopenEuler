#!/bin/bash
# vmval.sh OUT [NN...]: the checks of the 1.2.0 bundle on the board image; one record file per step.
# With step numbers, only those steps run again (in a VM prepared by a complete run).
cd $REPO/tmp/mbddf-1.2.0 || exit 1
OUT=$1; shift; ONLY=" $* "; mkdir -p $OUT; N=mb_ddf-1.2.0-rk1-aarch64
step() { [[ $ONLY == "  " || $ONLY == *" ${1%%-*} "* ]] || return 0; local f=$OUT/$1.txt t=$SECONDS; shift; { echo "\$ $*"; ./vm.sh "$*"; rc=$?; echo; echo "[exit $rc, $((SECONDS - t)) s]"; } > $f 2>&1; sed -i 's/\x1b\[[0-9;]*m//g' $f; echo "$(basename $f): exit $rc, $((SECONDS - t)) s"; }
if [[ $ONLY == "  " ]]; then
./vm.sh "[ -x /data/$N/uninstall.sh ] && /data/$N/uninstall.sh; date -s '$(date '+%F %T')' > /dev/null; rm -rf /data/$N /data/t; rm -f /etc/mb_ddf/dds.ini /dev/shm/*MB_DDF*; rm -f /dev/shm/*MB_DDF*; mkdir -p /data/t/lib-1.1.0 /data/t/lib-1.2.0 /data/t/old"
./vm.sh -put out-final/$N.tar.gz /data; ./vm.sh -put arm/* /data/t; ./vm.sh -put v110/mb_ddf-1.1.0-rk1-aarch64/lib/libMB_DDF.so.1.1.0 /data/t/lib-1.1.0/libMB_DDF.so.1
./vm.sh -put v110/mb_ddf-1.1.0-rk1-aarch64/tests v110/mb_ddf-1.1.0-rk1-aarch64/etc /data/t/old
fi
step 00-unpack "cd /data && sha256sum $N.tar.gz && tar -xzf $N.tar.gz && ls -l $N $N/lib $N/tests && uname -a && nproc"
./vm.sh -put arm/* /data/t; ./vm.sh "cp -a /data/$N/lib/*.so* /data/t/lib-1.2.0/; chmod +x /data/t/*"
step 01-full "cd /data/$N && ./tests/run_tests.sh --deep-sleep-pass always"
step 02-table-func "cd /data/$N && MB_DDF_CRC32=table ./tests/run_tests.sh --func"
step 03-install "cd /data/$N && ./install.sh && cat /etc/ld.so.conf.d/mb_ddf.conf && ls -l /usr/local/lib64/libMB_DDF*"
step 04-installed-func "cd /data/$N && ./tests/run_tests.sh --installed --func"
step 05-hello "cp /data/t/hello_mbddf /data/t/hello-direct /tmp && cd /tmp && (./hello_mbddf sub > hello-sub.txt 2>&1 &) && sleep 4 && ./hello-direct pub 5 && MB_DDF_CRC32=table ./hello_mbddf pub 3 && sleep 2 && pkill -x hello_mbddf; sleep 1; cat hello-sub.txt; rm -f /dev/shm/MB_DDF_V2_SHM /dev/shm/sem.MB_DDF_V2_SHM_sem /tmp/_MB_DDF_V2_SHM.init.lock; test \$(grep -c received: hello-sub.txt) = 8"
step 06-nonroot-func "chmod -R a+rX /data/$N && cd /tmp && runuser -u nobody -- /data/$N/tests/run_tests.sh --func"
step 07-uninstall "cd /data/$N && ./uninstall.sh && (ldconfig -p | grep -c MB_DDF || true) && ls /dev/shm"
./vm.sh "mkdir -p /etc/mb_ddf; printf '[dds]\nshared_memory_mib = 16\n' > /etc/mb_ddf/dds.ini"
step 08-logger-1.1.0-vs-1.2.0 "cd /data/t && for s in stall-app stall-lib inversion heap order order-paced flood; do for v in 1.1.0 1.2.0; do ./one.sh \$v \$s; done; done"
step 09-killed-waiter "cd /data/t && ./kw.sh 1.1.0; ./kw.sh 1.2.0; LD_LIBRARY_PATH=lib-1.2.0 ./stress-1.2.0 wait 20"
step 09b-reader-unsubscribed-by-another-thread "cd /data/t && for v in 1.1.0 1.2.0; do for m in unsub shared reuse cancel; do echo \"\$v \$(LD_LIBRARY_PATH=lib-\$v ./unsub-\$v \$m 2>&1)\"; done; done"
step 10-log-stress-and-exit "cd /data/t && export LD_LIBRARY_PATH=\$PWD/lib-1.2.0 && ./stress-1.2.0 log 12; ./stress-1.2.0 log 15 nodirect; (./loop.sh 15 plain > e1.txt & ./loop.sh 15 nodds > e2.txt & ./loop.sh 15 rtbusy > e3.txt & wait); cat e1.txt e2.txt e3.txt"
step 11-programs-built-with-1.1.0 "cd /data/t && echo \"self-test built with 1.1.0 (20 tests), 1.2.0 library:\"; MBDDF_INSTALLED_LIBDIR=/data/t/lib-1.2.0 ./old/tests/run_tests.sh --installed --func; for s in stall-app stall-lib; do echo \"1.1.0-built test program, 1.2.0 library: \$(MB_DDF_SHM_NAME=/MB_DDF_OLD LOGTEST_OUT=/dev/stderr LD_LIBRARY_PATH=lib-1.2.0 ./logtest-1.1.0 \$s 2>&1 >/dev/null | grep returned)\"; rm -f /dev/shm/*MB_DDF_OLD*; done; ./oldapp.sh /data/t/rk1_app-1.1.0 1.1.0 1.2.0"
step 12-versions-mixed "cd /data/t && ./mix.sh"
step 13-kernel-log "dmesg | grep -iE 'BUG:|WARNING: |Oops|hung task|rcu.*stall|segfault' || echo 'no kernel errors'; ls /dev/shm"
