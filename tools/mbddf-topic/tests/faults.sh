#!/bin/bash
# faults.sh OUT [NAME...]
#
# The self-test must notice a wrong library. For each fault of faults.py (or only the named ones) this builds the
# self-test with a copy of mbddf_topic.h that has that one fault and runs it; the run must fail. OUT is the folder
# of an earlier run_tests.sh OUT (its MB_DDF build is used again; nothing is rebuilt but the self-test).
# MB_DDF_SOURCE as for run_tests.sh.
#
# The fault readers-stop-too-early takes away the second read() after messages were lost. Only MB_DDF 1.2.1 and older
# need it: with 1.2.2 the fault changes nothing, so it is left out there. To try it, run both scripts with their source.
#
# Strictly one after the other: one compiler, then one test program (under timeout). About 15 s per fault.
set -u
HERE=$(cd "$(dirname "$0")" && pwd); LIB=$(dirname "$HERE"); REPO=$(cd "$LIB/../.." && pwd)
[ $# -ge 1 ] && [ -f "$1/build/mb_ddf/libMB_DDF.so" ] || { echo "usage: faults.sh OUT [NAME...]   (OUT from run_tests.sh, without --asan)"; exit 2; }
OUT=$(cd "$1" && pwd); shift
MBDDF=$OUT/build/mb_ddf; WORK=$OUT/faults; mkdir -p "$WORK"
MBDDF_SRC=${MB_DDF_SOURCE:-$REPO/tools/mb_ddf}
[ -d "$MBDDF_SRC/MB_DDF" ] || { echo "no MB_DDF source tree in $MBDDF_SRC: set MB_DDF_SOURCE to it"; exit 2; }
MBDDF_SRC=$(cd "$MBDDF_SRC" && pwd)
NAMES=${*:-$(python3 -I "$HERE/faults.py" "$LIB/include/mbddf_topic.h")} || exit 2
printf '[dds]\nshared_memory_mib = 16\ndefault_topic_ring_kib = 64\n' > "$WORK/dds-test.ini"
printf '[dds]\nshared_memory_mib = 1\ndefault_topic_ring_kib = 9\n' > "$WORK/dds-small.ini"
VERSION=$(sed -n 's/^project(MB_DDF VERSION \([0-9.]*\).*/\1/p' "$MBDDF_SRC/CMakeLists.txt")
TOTAL=0; MISSED=""
for NAME in $NAMES; do
  if [ "$NAME" = readers-stop-too-early ] && [ "$(printf '%s\n' 1.2.2 "$VERSION" | sort -V | head -1)" = 1.2.2 ]; then
    echo "  $NAME: left out, it needs the source of MB_DDF 1.2.1 or older (this is $VERSION)"; continue
  fi
  TOTAL=$((TOTAL + 1)); D=$WORK/$NAME; rm -rf "$D"; mkdir -p "$D"
  python3 -I "$HERE/faults.py" "$LIB/include/mbddf_topic.h" "$NAME" "$D/mbddf_topic.h" || exit 2
  if ! g++ -std=c++17 -O1 -I"$D" -I"$LIB/examples" -I"$LIB/tests" -I"$MBDDF_SRC" "$HERE/topic_selftest.cpp" \
         -L"$MBDDF" -lMB_DDF -Wl,-rpath,"$MBDDF" -pthread -o "$D/topic_selftest" 2> "$D/build.log"; then
    echo "  $NAME: does not compile (see $D/build.log)"; MISSED="$MISSED $NAME"; continue
  fi
  SHM=MB_DDF_SELFTEST_fault_$$
  MB_DDF_SHM_NAME=/$SHM timeout 120 "$D/topic_selftest" "$WORK/dds-test.ini" > "$D/selftest.txt" 2>&1; A=$?
  MB_DDF_SHM_NAME=/${SHM}_s timeout 60 "$D/topic_selftest" "$WORK/dds-small.ini" small-ring > "$D/small-ring.txt" 2>&1; B=$?
  rm -f /dev/shm/$SHM* /dev/shm/sem.$SHM* /tmp/_$SHM.*
  if [ $A -ne 0 ] || [ $B -ne 0 ]; then
    echo "  $NAME: noticed ($(cat "$D/selftest.txt" "$D/small-ring.txt" | grep -c UNEXPECTED) checks, exit $A/$B)"
  else
    echo "  $NAME: NOT NOTICED"; MISSED="$MISSED $NAME"
  fi
done
echo
if [ -z "$MISSED" ]; then echo "all $TOTAL faults were noticed"; exit 0; fi
echo "not noticed:$MISSED"; exit 1
