#!/bin/bash
# run_tests.sh OUT [--asan]
#
# Builds MB_DDF from its source, the examples and the self-test into OUT (a folder outside this tree) and runs:
#   1. the definitions of the framework document against the header and the example (check_doc.py);
#   2. image and event types that the library must refuse to compile (compile_fail.sh);
#   3. topic_selftest;
#   4. topic_selftest with the smallest ring, where publishing a 4 KiB image fails;
#   5. the two-process test: one reader process and one writer process, 3 s;
#   6. main and standby: two writer processes and a reader; the main is killed (kill -9) and started again, 5 s.
# --asan builds with the address and undefined-behaviour sanitizers. Needs cmake (3.16 or newer), g++ and python3.
#
# The MB_DDF source tree is ../mb_ddf (the repository); elsewhere give it in MB_DDF_SOURCE, for example the unpacked
# MB_DDF-1.2.0-src.tar.gz. The document is docs/mbddf-topic-framework.md of this folder (the released package) or
# of the repository.
#
# Limits, so that a mistake cannot take the machine down:
#   JOBS      compilers that run at a time (default 3); never unlimited;
#   TASK_CAP  how far the number of processes and threads of this user may grow while the tests run (default 2000,
#             ulimit -u). The tests themselves need fewer than 100; the margin is for other programs of the same user,
#             which count as well. A program that runs away gets "Resource temporarily unavailable" and fails;
#   every test program runs under timeout, one after the other; only step 5 (two) and step 6 (three) run some together.
set -u
HERE=$(cd "$(dirname "$0")" && pwd); LIB=$(dirname "$HERE"); REPO=$(cd "$LIB/../.." && pwd)
[ $# -ge 1 ] || { echo "usage: run_tests.sh OUT [--asan]"; exit 2; }
MBDDF_SRC=${MB_DDF_SOURCE:-$REPO/tools/mb_ddf}
[ -f "$MBDDF_SRC/CMakeLists.txt" ] && [ -d "$MBDDF_SRC/MB_DDF" ] ||
  { echo "no MB_DDF source tree in $MBDDF_SRC: set MB_DDF_SOURCE to it"; exit 2; }
MBDDF_SRC=$(cd "$MBDDF_SRC" && pwd)
DOC=$LIB/docs/mbddf-topic-framework.md; [ -f "$DOC" ] || DOC=$REPO/docs/mbddf-topic-framework.md
mkdir -p "$1" || exit 2
OUT=$(cd "$1" && pwd); MODE=${2:-}
case "$OUT/" in "$LIB"/*) echo "OUT must be outside $LIB"; exit 2;; esac
JOBS=${JOBS:-3}
case "$JOBS" in ''|*[!0-9]*|0) echo "JOBS must be a number from 1 up"; exit 2;; esac
if [ "$(id -u)" != 0 ]; then   # the limit does not apply to root (the board): there the fixed structure of the tests is the guard
  CAP=$(( $(ps -L -u "$(id -u)" --no-headers | wc -l) + ${TASK_CAP:-2000} ))
  NOW=$(ulimit -S -u)
  if [ "$NOW" = unlimited ] || [ "$CAP" -lt "$NOW" ]; then ulimit -S -u "$CAP" || echo "note: could not limit the number of tasks"; fi
fi
FLAGS="-O2 -g"
if [ "$MODE" = --asan ]; then
  FLAGS="-O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer"
  export ASAN_OPTIONS=alloc_dealloc_mismatch=0
fi
FAILED=""
fail() { echo "    FAILED: $1"; FAILED="$FAILED $1"; }

echo "== build (JOBS=$JOBS)"
cmake -S "$LIB" -B "$OUT/build" -DCMAKE_BUILD_TYPE=Check -DCMAKE_CXX_FLAGS="$FLAGS" -DMBDDF_TOPIC_BUILD_TESTS=ON \
      -DMB_DDF_SOURCE_DIR="$MBDDF_SRC" > "$OUT/configure.log" 2>&1 || { tail -20 "$OUT/configure.log"; exit 1; }
cmake --build "$OUT/build" -j "$JOBS" > "$OUT/build.log" 2>&1 || { grep -E -A4 'error|Error' "$OUT/build.log" | head -60; exit 1; }
echo "    built: $(cd "$OUT/build" && ls topic_selftest state_writer state_reader state_standby_reader event_writer event_reader | tr '\n' ' ')"

echo "== 1 definitions of the document"
if [ -f "$DOC" ]; then
  python3 -I "$HERE/check_doc.py" "$DOC" "$LIB/include/mbddf_topic.h" "$LIB/examples/device_state.h" || fail "document"
else
  echo "    [UNEXPECTED] docs/mbddf-topic-framework.md is not here"; fail "document"
fi

echo "== 2 types that must not compile"
"$HERE/compile_fail.sh" "$MBDDF_SRC" || fail "compile_fail"

NAME=MB_DDF_SELFTEST_topic_$$
clean() { rm -f /dev/shm/$NAME* /dev/shm/sem.$NAME* /tmp/_$NAME.*; }
trap clean EXIT
printf '[dds]\nshared_memory_mib = 16\ndefault_topic_ring_kib = 64\n' > "$OUT/dds-test.ini"
printf '[dds]\nshared_memory_mib = 1\ndefault_topic_ring_kib = 9\n' > "$OUT/dds-small.ini"

echo "== 3 self-test"
MB_DDF_SHM_NAME=/$NAME timeout 300 "$OUT/build/topic_selftest" "$OUT/dds-test.ini" > "$OUT/selftest.txt" 2>&1 || fail "self-test"
cat "$OUT/selftest.txt"

echo; echo "== 4 self-test with the smallest ring"
MB_DDF_SHM_NAME=/${NAME}_s timeout 60 "$OUT/build/topic_selftest" "$OUT/dds-small.ini" small-ring > "$OUT/small-ring.txt" 2>&1 || fail "small ring"
cat "$OUT/small-ring.txt"

echo; echo "== 5 two processes: a writer at full speed, a reader that falls behind now and then (3 s)"
MB_DDF_SHM_NAME=/$NAME timeout 60 "$OUT/build/topic_selftest" "$OUT/dds-test.ini" stress-reader local://selftest/stress 4 > "$OUT/stress-reader.txt" 2>&1 &
READER=$!
sleep 0.3
MB_DDF_SHM_NAME=/$NAME timeout 60 "$OUT/build/topic_selftest" "$OUT/dds-test.ini" stress-writer local://selftest/stress 3 > "$OUT/stress-writer.txt" 2>&1
WRITER_RC=$?
wait $READER; READER_RC=$?
cat "$OUT/stress-writer.txt" "$OUT/stress-reader.txt"
if [ $WRITER_RC -eq 0 ] && [ $READER_RC -eq 0 ]; then
  echo "    [ok]         every image the reader got was a complete one, although it lost messages many times"
else
  echo "    [UNEXPECTED] writer exit $WRITER_RC, reader exit $READER_RC"; fail "two processes"
fi

echo; echo "== 6 main and standby: two writers, the main is killed after 1.5 s and started again 1.5 s later"
export MB_DDF_SHM_NAME=/$NAME; F=local://selftest/failover
timeout 60 "$OUT/build/topic_selftest" "$OUT/dds-test.ini" failover-reader $F 5 > "$OUT/failover-reader.txt" 2>&1 & READER=$!
sleep 0.3
timeout 60 "$OUT/build/topic_selftest" "$OUT/dds-test.ini" paced-writer $F 6 5 > "$OUT/failover-main.txt" 2>&1 & MAIN=$!
sleep 0.2
timeout 60 "$OUT/build/topic_selftest" "$OUT/dds-test.ini" paced-writer $F 6 6 > "$OUT/failover-standby.txt" 2>&1 & STANDBY=$!
sleep 1.3
pkill -9 -P $MAIN; wait $MAIN 2>/dev/null; KILLED=$?
sleep 1.5
timeout 60 "$OUT/build/topic_selftest" "$OUT/dds-test.ini" paced-writer $F 2 5 > "$OUT/failover-main2.txt" 2>&1 & MAIN=$!
wait $READER; READER_RC=$?
wait $MAIN; MAIN_RC=$?; wait $STANDBY; STANDBY_RC=$?
unset MB_DDF_SHM_NAME
cat "$OUT/failover-reader.txt"
if [ $READER_RC -eq 0 ] && [ $MAIN_RC -eq 0 ] && [ $STANDBY_RC -eq 0 ] && [ $KILLED -eq 137 ]; then
  echo "    [ok]         the reader went from the main to the standby and back, always with whole images of the chosen writer"
else
  echo "    [UNEXPECTED] reader exit $READER_RC, killed main $KILLED, main started again $MAIN_RC, standby $STANDBY_RC"; fail "main and standby"
fi

if [ "$MODE" = --asan ]; then
  REPORTS=$(cat "$OUT"/selftest.txt "$OUT"/small-ring.txt "$OUT"/stress-*.txt "$OUT"/failover-*.txt | grep -c -E 'ERROR: AddressSanitizer|runtime error|LeakSanitizer' || true)
  echo; echo "== sanitizer reports: $REPORTS"; [ "$REPORTS" = 0 ] || fail "sanitizer"
fi
echo
if [ -z "$FAILED" ]; then echo "ALL PASSED"; exit 0; fi
echo "FAILED:$FAILED"; exit 1
