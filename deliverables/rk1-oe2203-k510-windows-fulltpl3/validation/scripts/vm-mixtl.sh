#!/bin/bash
# vm-mixtl.sh: missed periods second by second while set and monitor of fulltpl2 (MB_DDF 1.2.0) or of this program run next to the main program; twice
cd "$(dirname "$0")" || exit 1; T=$PWD; R=$(realpath ../../..); PY=$R/tmp/rk1-rtbench-venv/bin/python; V=$T/../vm; mkdir -p $V; export VM=vm; bad=0
say() { echo "$(date +%T) $*"; }
rm -f $V/stop $V/vm.json; $PY vmd.py $V 8 > vmd-mixtl.log 2>&1 & D=$!
for i in $(seq 240); do [ -f $V/vm.json ] && break; kill -0 $D 2> /dev/null || { say "the VM did not start"; tail -3 vmd-mixtl.log; exit 1; }; sleep 1; done; say "VM up: $(./vm.sh run uname -v)"
./vm.sh run "date -s '$(date '+%F %T')' > /dev/null; rm -f /etc/mb_ddf/dds.ini"
for i in 1 2; do ./vmtest.py mixtl-$i.json deploy_and_run mix_old_clients mix_new_clients > mixtl-$i.log 2>&1 || bad=1; say "timeline run $i done"; done
say "kernel log: $(./vm.sh run "dmesg | grep -ciE 'BUG:|WARNING: |Oops|hung task|rcu.*stall|segfault'") faults"; touch $V/stop; wait $D; tail -1 vmd-mixtl.log; exit $bad
