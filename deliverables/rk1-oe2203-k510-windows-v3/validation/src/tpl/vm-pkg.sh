#!/bin/bash
# vm-pkg.sh: pkgboard.py alone (programs built by the Windows tools, on the board image), in a VM of its own; vm-all.sh found pkgboard.py not executable
cd "$(dirname "$0")" || exit 1; T=$PWD; R=$(realpath ../../..); PY=$R/tmp/rk1-rtbench-venv/bin/python; V=$T/../vm; mkdir -p $V; export VM=vm; bad=0
say() { echo "$(date +%T) $*"; }
rm -f $V/stop $V/vm.json; $PY vmd.py $V 8 > vmd-pkg.log 2>&1 & D=$!
for i in $(seq 240); do [ -f $V/vm.json ] && break; kill -0 $D 2> /dev/null || { say "the VM did not start"; tail -3 vmd-pkg.log; exit 1; }; sleep 1; done; say "VM up: $(./vm.sh run uname -v)"
./vm.sh run "date -s '$(date '+%F %T')' > /dev/null; rm -f /etc/mb_ddf/dds.ini"
./pkgboard.py pkgboard.json > pkgboard.log 2>&1 || bad=1; say "pkgboard: $(grep -c '"exit": 0' pkgboard.json) programs ended with 0"
say "kernel log: $(./vm.sh run "dmesg | grep -ciE 'BUG:|WARNING: |Oops|hung task|rcu.*stall|segfault'") faults"; touch $V/stop; wait $D; tail -1 vmd-pkg.log; exit $bad
