#!/bin/sh
# one.sh VERSION SCENARIO: one logtest scenario in its own shared memory segment
export MB_DDF_SHM_NAME=/MB_DDF_LOGTEST_$$ LOGTEST_OUT=out.$1.$2.txt LD_LIBRARY_PATH=$PWD/lib-$1
rm -f "$LOGTEST_OUT"
timeout 60 ./logtest-$1 "$2" >/dev/null 2>console.$1.$2.txt; rc=$?
sed "s/^/$1 /" "$LOGTEST_OUT" 2>/dev/null
[ $rc = 0 ] || echo "$1 $2: EXIT CODE $rc"
rm -f /dev/shm/*LOGTEST_$$*
