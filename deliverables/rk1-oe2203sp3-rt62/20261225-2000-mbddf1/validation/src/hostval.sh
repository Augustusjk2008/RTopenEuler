#!/bin/bash
# hostval.sh GROUP...: the checks of the 1.2.1 source on an x86-64 PC, in groups of about a minute; records in hostval/.
# native/, tsan/ and asan/ are CMake builds of tools/mb_ddf (-O1 -g; the second with -fsanitize=thread, the third with
# -fsanitize=address,undefined), native-1.2.0/ is the released 1.2.0 source; rtbox.sh runs a command with real-time priorities.
# Groups: build func func-rt neg kill lock lock-rt mixed other exit perf.   hostsum.sh OUT.txt writes the summary.
cd "$(dirname "$0")" || exit 1
export PATH=$PWD/../winsdk-inputs/cmake-venv/bin:$PATH; H=hostval; mkdir -p $H/bin
export TSAN_OPTIONS="report_thread_leaks=0 suppressions=$PWD/tsan.supp" ASAN_OPTIONS="alloc_dealloc_mismatch=0"
B=$PWD/$H/bin
r() { local f=$H/$1.txt t=$SECONDS; shift; "$@" > "$f" 2>&1; echo "[exit $?] $((SECONDS - t)) s" >> "$f"; echo "$(basename "$f"): $(tail -1 "$f")"; }
unsub() { for m in unsub shared reuse cancel; do "$1" $m 2>&1; done; }
build() {
  for d in native tsan asan; do cmake --build $d -j 3 > $H/build-$d.log 2>&1 || { echo "$d: build failed"; exit 1; }; done
  local d p f
  for d in native tsan asan; do
    case $d in native) f="";; tsan) f="-fsanitize=thread";; asan) f="-fsanitize=address,undefined -fno-omit-frame-pointer";; esac
    for p in stress/stress stress/exitlog unsub/unsub lock/lockstress; do
      g++ -std=c++20 -O1 -g $f $p.cpp -I../../tools/mb_ddf -L$d -lMB_DDF $([ $p = lock/lockstress ] || echo "-Wl,-rpath,$PWD/$d") -pthread -o $H/bin/$(basename $p)-$d 2> $H/build-$(basename $p)-$d.log & done; wait; done
  ls $H/bin | wc -l; }
for g in "$@"; do case $g in
  build) build;;
  func) r func-native ./func.sh native & r func-asan ./func.sh asan & r func-tsan setarch -R ./func.sh tsan & r func-nopi lock/nopi ./func.sh native & wait;;
  func-rt) r func-rt-native ./rtbox.sh ./func.sh native; r func-rt-asan ./rtbox.sh ./func.sh asan; r func-rt-tsan ./rtbox.sh setarch -R ./func.sh tsan;;
  neg) r neg-v120 ./rtbox.sh ./func.sh neg/v120;;
  kill) r kill-native $B/stress-native wait 20 & r kill-tsan setarch -R $B/stress-tsan wait 20 & r kill-asan $B/stress-asan wait 20 & r unsub-native unsub $B/unsub-native & r unsub-asan unsub $B/unsub-asan & wait;;
  lock) r lock-native env LD_LIBRARY_PATH=$PWD/native $B/lockstress-native run 15 $PWD/native $PWD/native & r lock-asan env LD_LIBRARY_PATH=$PWD/asan $B/lockstress-asan run 15 $PWD/asan $PWD/asan 3 & r lock-tsan setarch -R env LD_LIBRARY_PATH=$PWD/tsan $B/lockstress-tsan run 15 $PWD/tsan $PWD/tsan 5 & wait;;
  lock-rt) r lock-rt-native ./rtbox.sh env LD_LIBRARY_PATH=$PWD/native $B/lockstress-native run 20 $PWD/native $PWD/native; r lock-rt-asan ./rtbox.sh env LD_LIBRARY_PATH=$PWD/asan $B/lockstress-asan run 15 $PWD/asan $PWD/asan 3; r lock-rt-tsan ./rtbox.sh setarch -R env LD_LIBRARY_PATH=$PWD/tsan $B/lockstress-tsan run 15 $PWD/tsan $PWD/tsan 5;;
  mixed) r mixed-user env LD_LIBRARY_PATH=$PWD/native $B/lockstress-native run 15 $PWD/native $PWD/native-1.2.0; r mixed-rt ./rtbox.sh env LD_LIBRARY_PATH=$PWD/native $B/lockstress-native run 15 $PWD/native $PWD/native-1.2.0; r mixed-rt-2 ./rtbox.sh env LD_LIBRARY_PATH=$PWD/native $B/lockstress-native run 15 $PWD/native-1.2.0 $PWD/native; r mixed-old ./rtbox.sh env LD_LIBRARY_PATH=$PWD/native $B/lockstress-native run 10 $PWD/native-1.2.0 $PWD/native-1.2.0;;
  other) r log-native $B/stress-native log 12 & r log-native2 $B/stress-native log 12 nodirect & r log-tsan setarch -R $B/stress-tsan log 12 & wait;;
  exit) r exit-native stress/exitloop.sh $B/exitlog-native 40 plain & r exit-native2 stress/exitloop.sh $B/exitlog-native 40 nodds & r exit-tsan stress/exitloop.sh $B/exitlog-tsan 12 plain & r exit-asan stress/exitloop.sh $B/exitlog-asan 12 plain & wait;;
  perf) for i in 1 2 3; do for v in native-1.2.0 native; do LD_LIBRARY_PATH=$PWD/$v lock/contend 1; LD_LIBRARY_PATH=$PWD/$v lock/contend 1 1000 | sed 's/$/  (1000 per second and publisher)/'; done; done > $H/perf.txt; tail -20 $H/perf.txt;;
  *) echo "unknown group $g"; exit 2;; esac; done
