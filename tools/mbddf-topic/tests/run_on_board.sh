#!/bin/sh
# run_on_board.sh: runs the self-test on the board, in the folder that build-rk1.sh made.
# When MB_DDF is not installed on the board, point to its library:  LD_LIBRARY_PATH=<bundle>/lib ./run_on_board.sh
# Uses its own shared-memory segments (MB_DDF_SELFTEST_*), not the one of running applications, and removes them.
# Starts three test programs one after the other, then one reader and one writer together; nothing else.
D=$(cd "$(dirname "$0")" && pwd)
N=MB_DDF_SELFTEST_topic_$$
T=${TMPDIR:-/tmp}
printf '[dds]\nshared_memory_mib = 16\ndefault_topic_ring_kib = 64\n' > "$T/$N.ini"
printf '[dds]\nshared_memory_mib = 1\ndefault_topic_ring_kib = 9\n' > "$T/$N-small.ini"
MB_DDF_SHM_NAME=/$N "$D/topic_selftest" "$T/$N.ini"; A=$?
MB_DDF_SHM_NAME=/${N}_s "$D/topic_selftest" "$T/$N-small.ini" small-ring; B=$?
echo
echo "two processes: a writer at full speed, a reader that falls behind now and then (3 s)"
MB_DDF_SHM_NAME=/$N "$D/topic_selftest" "$T/$N.ini" stress-reader local://selftest/stress 4 > "$T/$N-reader.txt" 2>&1 &
READER=$!
sleep 1
MB_DDF_SHM_NAME=/$N "$D/topic_selftest" "$T/$N.ini" stress-writer local://selftest/stress 3; W=$?
wait $READER; R=$?
cat "$T/$N-reader.txt"
rm -f /dev/shm/$N* /dev/shm/sem.$N* /tmp/_$N.* "$T/$N.ini" "$T/$N-small.ini" "$T/$N-reader.txt"
echo
if [ $A -eq 0 ] && [ $B -eq 0 ] && [ $W -eq 0 ] && [ $R -eq 0 ]; then echo "ALL PASSED"; exit 0; fi
echo "FAILED: self-test $A, small ring $B, writer $W, reader $R"; exit 1
