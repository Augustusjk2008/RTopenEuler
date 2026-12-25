#!/bin/bash
# misc-host.sh: two more host checks of the template: the record limit, and a main program that is stopped (as at a breakpoint)
R=$REPO; W=$R/tmp/mbddf-1.2.1/tpl; D=$W/misc; rm -rf $D; mkdir -p $D/lim $D/stop; T=$R/tools/rk1-app-template-full/src
drop() { rm -f /dev/shm/$1 /dev/shm/sem.$1_sem /tmp/_$1.init.lock; }
# 1. the same sources with a limit of 3,000 records
cp -r $T $D/src; sed -i "s/kRecordLimit = 600'000/kRecordLimit = 3'000/" $D/src/app_config.h; grep -q "3'000" $D/src/app_config.h || exit 1
g++ -std=c++20 -O2 -I$D/src -isystem $R/tools/mb_ddf $(find $D/src -name '*.cpp') $(ls $W/obj-native/lib_*.o) -pthread -o $D/lim/rk1_limit || exit 1
echo "## record limit: copy of the final sources with kRecordLimit = 3'000, host build, 6 s run"
cd $D/lim; export MB_DDF_SHM_NAME=/APPTPL_LIM; ./rk1_limit run 6 > main.log 2>&1; echo "exit $?"
grep -hE "limit of|recorded" main.log | sed -E "s/^[^]]*\] //; s|$D/lim/||g"
f=$(ls *.sdl); ./rk1_limit dump $f 2998 5 > dump.txt 2> dump.err; sed "s|$D/lim/||g" dump.err dump.txt | grep records
python3 -I -c "import json,sys; d=json.loads(open('dump.txt').read()[open('dump.txt').read().index('['):]); print('dump from 2998, 5 asked:', len(d), 'records, sequences', [x['sequence'] for x in d])"; drop APPTPL_LIM
# 2. the main program is stopped while another process publishes to a topic on which its callback thread waits
echo; echo "## main program stopped (SIGSTOP, like all-stop at a breakpoint) while another process publishes to a topic it waits on"
cd $D/stop; cp $W/native rk1_stop; export MB_DDF_SHM_NAME=/APPTPL_STOP; ./rk1_stop > main.log 2>&1 & p=$!; sleep 3
kill -STOP $p; echo "main stopped"
for v in 10 20 30; do t=$(date +%s%N); timeout 10 ./rk1_stop set $v > /dev/null; rc=$?; echo "set $v: exit $rc after $(( ($(date +%s%N) - t) / 1000000 )) ms"; done
sleep 3; kill -CONT $p; echo "main continued"; sleep 1.5; kill -INT $p; wait $p; echo "main exit $?, received:"
grep -oE "cmd://motor/setpoint #[0-9]+: new target (10|20|30) deg from process [0-9]+" main.log; echo "watchdog alarms: $(grep -c '\[watchdog\]' main.log)"; drop APPTPL_STOP
