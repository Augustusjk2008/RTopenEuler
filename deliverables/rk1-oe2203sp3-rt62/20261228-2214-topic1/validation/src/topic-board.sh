#!/bin/bash
# topic-board.sh: the self-test and the examples of mbddf-topic on the board image, with the library of the MB_DDF 1.2.2 bundle; in the folder of build-rk1.sh with lib/
cd "$(dirname "$(realpath "$0")")" || exit 1; export LD_LIBRARY_PATH=$PWD/lib; bad=0; N=/dev/shm/MB_DDF_V2_SHM
fresh() { rm -f $N /dev/shm/sem.MB_DDF_V2_SHM_sem; }
uname -v; sha256sum lib/libMB_DDF.so.1
echo "== run_on_board.sh"; timeout 600 ./run_on_board.sh; rc=$?; echo "exit $rc"; [ $rc = 0 ] || bad=1
echo "== state_reader and state_writer"; fresh; ./state_reader > r.txt 2>&1 & r=$!; sleep 0.5; ./state_writer; a=$?; wait $r; echo "writer exit $a, reader exit $?"; [ $a = 0 ] || bad=1
echo "reader: $(grep -c "^read()  cycle" r.txt) lines of read() with data, $(grep -c "^wait()  cycle" r.txt) lines of wait() with data, $(grep -c "nothing new" r.txt) time-outs"; tail -3 r.txt
echo "== event_reader and event_writer"; ./event_reader > e.txt 2>&1 & r=$!; sleep 1; ./event_writer; a=$?; wait $r; echo "writer exit $a, reader exit $?"; [ $a = 0 ] || bad=1; tail -3 e.txt
echo "== state_standby_reader; state_writer 5 (main) is killed after about 2 s and started again 2 s later, state_writer 6 (standby) goes on"; fresh
./state_standby_reader > s.txt 2>&1 & r=$!; sleep 0.5; ./state_writer 6 > /dev/null 2>&1 & b=$!; ./state_writer 5 > /dev/null 2>&1 & m=$!; sleep 2; kill -9 $m; wait $m 2> /dev/null; sleep 1.5; ./state_writer 5 > /dev/null 2>&1; wait $b; wait $r; a=$?; echo "reader exit $a"; [ $a = 0 ] || bad=1; tail -12 s.txt
echo "== afterwards"; fresh; echo "left in /dev/shm: $(ls /dev/shm | wc -l)"; echo "kernel messages about faults: $(dmesg | grep -ciE 'BUG:|WARNING: |Oops|hung task|rcu.*stall|segfault')"; exit $bad
