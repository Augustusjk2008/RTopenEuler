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
