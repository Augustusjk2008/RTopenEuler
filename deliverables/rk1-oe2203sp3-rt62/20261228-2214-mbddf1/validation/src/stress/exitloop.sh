#!/bin/bash
# exitloop.sh PROGRAM COUNT MODE: every run must print the 100 last lines and exit with 0
prog=$1 n=$2 mode=$3; bad=0; short=0; other=0
export MB_DDF_SHM_NAME=/MB_DDF_EXIT_$$ TSAN_OPTIONS="report_thread_leaks=0" ASAN_OPTIONS=detect_leaks=0
for ((i = 0; i < n; i++)); do
  out=$(setarch -R timeout 20 $prog $mode 2>&1); rc=$?
  [ $rc = 0 ] || { bad=$((bad+1)); [ $bad = 1 ] && printf '%s\n' "$out" | grep -av "last line\|busy" | head -30 > $(basename $prog)-$mode.err; }
  [ "$(grep -ac 'last line' <<<"$out")" = 100 ] || short=$((short+1))
  rm -f /dev/shm$MB_DDF_SHM_NAME /dev/shm/sem.${MB_DDF_SHM_NAME#/}_sem /tmp/_${MB_DDF_SHM_NAME#/}.init.lock
done
echo "$(basename $prog) $mode: $n runs, $bad with an error, $short with lines missing"
