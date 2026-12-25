#!/bin/bash
# stage.sh: kt/ = the self-tests that run without extra libraries, plus a runner that prints one line per test program
cd "$(dirname "$(realpath "$0")")"; rm -rf kt; mkdir -p kt/bin
S=src/tools/testing/selftests; I=install
p() { local g=$1; shift; mkdir -p kt/bin/$g; for f in "$@"; do cp "$I/$g/$f" kt/bin/$g/ 2>/dev/null || cp "$S/$g/$f" kt/bin/$g/; done; }
p arm64 fake_sigreturn_bad_magic fake_sigreturn_bad_size fake_sigreturn_bad_size_for_magic0 fake_sigreturn_duplicated_fpsimd fake_sigreturn_misaligned_sp fake_sigreturn_missing_fpsimd mangle_pstate_invalid_compat_toggle mangle_pstate_invalid_daif_bits mangle_pstate_invalid_mode_el1h mangle_pstate_invalid_mode_el1t mangle_pstate_invalid_mode_el2h mangle_pstate_invalid_mode_el2t mangle_pstate_invalid_mode_el3h mangle_pstate_invalid_mode_el3t tags_test
cp $I/arm64/fpsimd-test $I/arm64/fpsimd-stress kt/bin/
p breakpoints breakpoint_test_arm64; p cgroup test_core test_freezer test_memcontrol; p core close_range_test; p filesystems devpts_pts dnotify_test
mkdir -p kt/bin/futex; cp $I/futex/functional/futex_* kt/bin/futex/
p ipc msgque; p kcmp kcmp_test; p membarrier membarrier_test_multi_thread membarrier_test_single_thread; p mincore mincore_selftest
p pidfd pidfd_fdinfo_test pidfd_getfd_test pidfd_open_test pidfd_poll_test pidfd_setns_test pidfd_test pidfd_wait
p proc fd-001-lookup fd-002-posix-eq fd-003-kthread proc-loadavg-001 proc-multiple-procfs proc-pid-vm proc-self-map-files-001 proc-self-map-files-002 proc-self-syscall proc-self-wchan proc-uptime-001 proc-uptime-002 read self setns-dcache setns-sysvipc thread-self
p ptrace get_syscall_info peeksiginfo vmaccess; p seccomp seccomp_bpf; p sigaltstack sas; p sync sync_test; p timens clock_nanosleep exec futex procfs timens timer timerfd
p timers posix_timers nanosleep nsleep-lat inconsistency-check mqueue-lat set-timer-lat threadtest rtcpie; p tmpfs bug-link-o-tmpfile
mkdir -p kt/bin/rseq; cp $S/rseq/basic_test $S/rseq/basic_percpu_ops_test $S/rseq/librseq.so kt/bin/rseq/
cp $S/vm/{map_hugetlb,mlock2-tests,mremap_dontunmap,on-fault-limit,thuge-gen,virtual_address_range,compaction_test,map_populate,transhuge-stress,userfaultfd,gup_benchmark} kt/bin/ 2>/dev/null; mkdir -p kt/bin/vm; mv kt/bin/{map_hugetlb,mlock2-tests,mremap_dontunmap,on-fault-limit,map_populate} kt/bin/vm/ 2>/dev/null; rm -f kt/bin/{thuge-gen,virtual_address_range,compaction_test,transhuge-stress,userfaultfd,gup_benchmark}
cat > kt/run.sh <<'E'
#!/bin/bash
# run.sh: every self-test once; "name exit-code"; output of each in out/
cd "$(dirname "$0")"; mkdir -p out; uname -v; cat /proc/cmdline
mkdir -p /tmp/k; ip link add dummy0 type dummy 2>/dev/null
one() { local n=${1//\//.}; ( cd bin/$(dirname $1); LD_LIBRARY_PATH=. timeout 60 ./$(basename $1) ${@:2} ) > out/$n.txt 2>&1; echo "$1 $?"; }
for f in $(cd bin && find . -mindepth 2 -type f ! -name "*.so" | sed 's|^\./||' | sort); do
  case $f in timers/inconsistency-check) one $f -t 3;; timers/nsleep-lat|timers/threadtest) one $f;; *) one $f;; esac
done
# FPSIMD registers across context switches, on every CPU, while signals arrive; it reports and exits on the first difference
( cd bin; for i in $(seq $(nproc)) x; do ./fpsimd-test & done; sleep 8; pkill -USR1 fpsimd-test; sleep 2; pkill -TERM fpsimd-test; wait ) > out/fpsimd-test.txt 2>&1
echo "fpsimd-test mismatches=$(grep -c -i mismatch out/fpsimd-test.txt) runs=$(grep -c "iterations=" out/fpsimd-test.txt)"
E
chmod +x kt/run.sh; find kt/bin -type f | wc -l
