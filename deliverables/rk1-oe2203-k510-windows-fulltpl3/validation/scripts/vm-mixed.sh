#!/bin/bash
# vm-mixed.sh: the template next to the published fulltpl2 (MB_DDF 1.2.0) twice more, with the output of both programs, and other_processes as a comparison
cd "$(dirname "$0")" || exit 1; T=$PWD; R=$(realpath ../../..); PY=$R/tmp/rk1-rtbench-venv/bin/python; V=$T/../vm; mkdir -p $V; export VM=vm; bad=0
say() { echo "$(date +%T) $*"; }
rm -f $V/stop $V/vm.json; $PY vmd.py $V 8 > vmd-mixed.log 2>&1 & D=$!
for i in $(seq 240); do [ -f $V/vm.json ] && break; kill -0 $D 2> /dev/null || { say "the VM did not start"; tail -3 vmd-mixed.log; exit 1; }; sleep 1; done; say "VM up: $(./vm.sh run uname -v)"
./vm.sh run "date -s '$(date '+%F %T')' > /dev/null; rm -f /etc/mb_ddf/dds.ini"
for i in 1 2; do echo "host load: $(cat /proc/loadavg)"; ./vmtest.py mixed-$i.json deploy_and_run together_with_mbddf_1_2_0 other_processes > mixed-$i.log 2>&1 || bad=1; say "mixed run $i: $(python3 -c "import json; d=json.load(open('mixed-$i.json')); print({k: v.get('loops', v.get('segment_created_by_1.2.1', {}).get('loops')) for k, v in d.items()})")"; done
say "kernel log: $(./vm.sh run "dmesg | grep -ciE 'BUG:|WARNING: |Oops|hung task|rcu.*stall|segfault'") faults"; touch $V/stop; wait $D; tail -1 vmd-mixed.log; exit $bad
