#!/bin/bash
# hostval.sh OUT.txt: the checks of the 1.2.0 source on an x86-64 PC. native/, tsan/ and asan/ are CMake builds of
# tools/mb_ddf (-O1 -g; the second with -fsanitize=thread, the third with -fsanitize=address,undefined).
cd $REPO/tmp/mbddf-1.2.0 || exit 1
export PATH=$PWD/../winsdk-inputs/cmake-venv/bin:$PATH OUT=$1; R=hostval; rm -rf $R; mkdir -p $R/bin
export TSAN_OPTIONS="report_thread_leaks=0 suppressions=$PWD/tsan.supp" ASAN_OPTIONS="alloc_dealloc_mismatch=0"
for d in native tsan asan; do cmake --build $d -j 4 > $R/build-$d.log 2>&1 || exit 1; done
flags() { case $1 in native) echo "";; tsan) echo "-fsanitize=thread";; asan) echo "-fsanitize=address,undefined -fno-omit-frame-pointer";; esac; }
for d in native tsan asan; do for p in stress/stress stress/exitlog unsub/unsub; do
  g++ -std=c++20 -O1 -g $(flags $d) $p.cpp -I../../tools/mb_ddf -L$d -lMB_DDF -Wl,-rpath,$PWD/$d -pthread -o $R/bin/$(basename $p)-$d & done; wait; done
# the final self-test with the 1.1.0 library (without the calls of flush(), which 1.1.0 does not have), complete and only its last test;
# neg/onebit is 1.2.0 with one line changed: a publisher ignores the mark that another one died while waking (perf-src/, RingBuffer.cpp)
cmake --build neg/onebit -j 4 > $R/build-onebit.log 2>&1 || exit 1; rm -rf neg/v110; mkdir -p neg/v110; cp -P native-old/libMB_DDF.so* neg/v110/; T=../../tools/mb_ddf/tests
for k in "" -24; do sed 's/logger\.flush();/(void)0;/' $T/mbddf_selftest.cpp > neg/v110/selftest$k.cpp; done; cp $T/test_util.h neg/v110/
sed -i '/^    const Test tests\[\] = {$/,/^    };$/{/{"/{/t_killed_waiter/!d}}' neg/v110/selftest-24.cpp
for k in "" -24; do g++ -std=c++20 -O1 -g -DMBDDF_EXPECTED_VERSION='"1.1.0"' neg/v110/selftest$k.cpp -Iold-src/tools/mb_ddf -Lneg/v110 -lMB_DDF -Wl,-rpath,'$ORIGIN' -pthread -o neg/v110/mbddf_selftest$k 2> $R/build-neg$k.log & done; wait
mkdir -p neg/v110-24; cp -P neg/v110/libMB_DDF.so* neg/v110-24/; mv neg/v110/mbddf_selftest-24 neg/v110-24/mbddf_selftest
g++ -std=c++20 -O1 -g exitstall/exitstall.cpp -I../../tools/mb_ddf -Lnative -lMB_DDF -Wl,-rpath,$PWD/native -pthread -o $R/bin/exitstall-1.2.0 &
g++ -std=c++20 -O1 -g -DOLD exitstall/exitstall.cpp -Iold-src/tools/mb_ddf -Lneg/v110 -lMB_DDF -Wl,-rpath,$PWD/neg/v110 -pthread -o $R/bin/exitstall-1.1.0 & wait
stall() { for m in "$@"; do ( export MB_DDF_SHM_NAME=/MB_DDF_STALL_$V$m; $R/bin/exitstall-$V $m 10; rm -f /dev/shm/{,sem.}MB_DDF_STALL_$V$m* /tmp/_MB_DDF_STALL_$V$m.* ) > $R/stall-$V-$m.tmp 2>&1 & done; wait; for m in "$@"; do cat $R/stall-$V-$m.tmp; done; }
# groups, one after the other; the parts of a group run at the same time
r() { local f=$R/$1.txt; shift; "$@" > "$f" 2>&1; echo "[exit $?]" >> "$f"; }
(r neg-v110 ./func.sh neg/v110 & r neg-v110-24 ./func.sh neg/v110-24 & r neg-onebit ./func.sh neg/onebit & wait) &
r func-native ./func.sh native & A=$!; r func-tsan setarch -R ./func.sh tsan & B=$!; r func-asan ./func.sh asan & wait $A $B $!
r kill-native $R/bin/stress-native wait 20 & r unsub-native bash -c "for m in unsub shared reuse cancel; do echo \"\$($R/bin/unsub-native \$m 2>&1)\"; done" & wait
r kill-tsan setarch -R $R/bin/stress-tsan wait 20 & r unsub-asan bash -c "for m in unsub shared reuse cancel; do echo \"\$($R/bin/unsub-asan \$m 2>&1)\"; done" & wait
r kill-asan $R/bin/stress-asan wait 20 & r exit-tsan stress/exitloop.sh $R/bin/exitlog-tsan 12 plain & r exit-asan stress/exitloop.sh $R/bin/exitlog-asan 12 plain & wait
r log-native $R/bin/stress-native log 12 nodirect & r log-native2 $R/bin/stress-native log 12 & wait
(V=1.1.0; r stall-1.1.0 stall normal quiet) & (V=1.2.0; r stall-1.2.0 stall normal queued nodds quiet) &
r log-tsan setarch -R $R/bin/stress-tsan log 12 & r exit-native stress/exitloop.sh $R/bin/exitlog-native 40 plain & r exit-native2 stress/exitloop.sh $R/bin/exitlog-native 40 nodds & wait
sum() { local f=$R/$1.txt; echo "$2"; grep -aE "RESULT|^(OK|FAIL|HANG|BAD)|FAIL |runs,|rounds|^\[exit" $f | sed 's/^/    /'; echo "    reports of the sanitizer: $(grep -acE 'WARNING: ThreadSanitizer|ERROR: AddressSanitizer|runtime error|LeakSanitizer' $f)"; }
{ echo "# Host checks of the MB_DDF 1.2.0 source: x86-64 Linux, g++ $(g++ -dumpfullversion), $(nproc) CPUs, normal user (no real-time priorities)"; echo
  echo "## functional suite (mbddf_selftest)"; for d in native tsan asan; do sum func-$d "$d"; done; echo
  echo "## programs that wait or publish are killed at random moments for 20 s; one waiter without a timeout and one publisher must not notice (src/stress.cpp wait)"; for d in native tsan asan; do sum kill-$d "$d"; done; echo
  echo "## a reader blocked without a timeout: unsubscribed by another thread, shared by two threads, its slot reused, its thread cancelled (src/unsub.cpp)"; for d in native asan; do sum unsub-$d "$d"; done; echo
  echo "## many threads log at once, with and without the topic lock, while others change settings and flush; every line comes out once or is counted as dropped (src/stress.cpp log)"
  sum log-native "native, with fork()"; sum log-native2 "native, normal threads write directly"; sum log-tsan "tsan"; echo
  echo "## the program ends with 100 lines in the queue (src/exitlog.cpp)"; sum exit-native native; sum exit-native2 "native, no DDSCore: no output thread was started"; sum exit-tsan tsan; sum exit-asan asan; echo
  echo "## the program returns from main() while its terminal is stuck: if a thread waits for the terminal, the end waits too, with both versions (src/exitstall/exitstall.cpp)"
  for v in 1.1.0 1.2.0; do echo "$v"; grep -a . $R/stall-$v.txt | sed 's/^/    /'; done; echo
  echo "## the new tests must fail on faulty code"
  neg() { echo "$2"; grep -aE "FAIL|^ {7}|RESULT|^\[exit" $R/$1.txt | grep -av "WARN" | sed 's/^/    /'; }
  neg neg-v110 "the final self-test with the 1.1.0 library (test 22 blocks there, so the run ends with it)"; neg neg-v110-24 "only the last test (24), with the 1.1.0 library"
  neg neg-onebit "1.2.0 with one line changed: a publisher ignores the mark left by another one that died while waking"; echo
  echo "## speed, 1.1.0 and 1.2.0 with the default build options, three runs each in turn (mbddf_perf --quick, normal priority, table CRC); median of the round trip in us, messages per second"
  printf '    %-8s %14s %14s %12s %10s %10s %10s\n' version "64 B blocking" "1 KiB blocking" "64 B" "1 KiB" "16 KiB" "64 KiB"
  for v in old new; do for i in 1 2 3; do awk -v v=$([ $v = old ] && echo 1.1.0 || echo 1.2.0) '/blocking \(SCHED_OTHER\) +64 /{l=$5} /blocking \(SCHED_OTHER\) +1024 /{m=$5} /^ +64 +[0-9]+ +[0-9.]+/{a=$2} /^ +1024 +[0-9]+ +[0-9.]+/{b=$2} /^ +16384 +[0-9]+ +[0-9.]+/{c=$2} /^ +65536 +[0-9]+ +[0-9.]+/{d=$2} END{printf "    %-8s %14s %14s %12s %10s %10s %10s\n", v, l, m, a, b, c, d}' run/perf-$v-$i.txt; done; done; } > "$OUT"
