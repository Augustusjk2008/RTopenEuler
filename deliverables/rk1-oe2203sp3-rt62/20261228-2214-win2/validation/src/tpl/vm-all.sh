#!/bin/bash
# vm-all.sh: start one VM with the board image and run every board test of the Windows packages and the full template on it, one after another:
# vmtest.py (functions), gw.sh (gateway), off.sh (RK1_DEPLOY_MB_DDF OFF), pkgboard.py (programs built by the Windows tools), gdbtest.py (Windows gdb.exe)
cd "$(dirname "$0")" || exit 1; T=$PWD; R=$(realpath ../../..); PY=$R/tmp/rk1-rtbench-venv/bin/python; V=$T/../vm; mkdir -p $V; export VM=vm; bad=0
say() { echo "$(date +%T) $*"; }
rm -f $V/stop $V/vm.json; $PY vmd.py $V 8 > vmd.log 2>&1 & D=$!
for i in $(seq 240); do [ -f $V/vm.json ] && break; kill -0 $D 2> /dev/null || { say "the VM did not start"; tail -3 vmd.log; exit 1; }; sleep 1; done; say "VM up: $(./vm.sh run uname -v)"
./vm.sh run "date -s '$(date '+%F %T')' > /dev/null; rm -f /etc/mb_ddf/dds.ini"; rm -f vmtest.json
./vmtest.py vmtest.json > vmtest.log 2>&1 || bad=1; say "vmtest: $(python3 -c "import json; d=json.load(open('vmtest.json')); print(len(d), 'cases,', sum('EXCEPTION' in v for v in d.values()), 'exceptions,', sum(v['took_s'] for v in d.values()), 's')")"
./vm.sh run 'sha256sum /data/app/rk1_app /data/app/lib/libMB_DDF.so.1' > on-board.sha256
./vm.sh put gw.sh /tmp; ./vm.sh run 'bash /tmp/gw.sh' 2>&1 | sed 's/\x1b\[[0-9;]*m//g' > gateway-vm.txt; say "gateway: $(grep -c 'exit 0' gateway-vm.txt) of 2 sides ended with 0"
./off.sh $REPO/deliverables/rk1-oe2203sp3-rt62/20261228-2214-win2/rk1-app-template-full.zip $R/tmp/sp-test/install/rk1-sysroot > off.txt 2>&1; say "off: $(tail -1 off.txt)"
./pkgboard.py pkgboard.json > pkgboard.log 2>&1 || bad=1; say "pkgboard: $(grep -c '"exit": 0' pkgboard.json) programs ended with 0"
./gdbtest.py gdbtest.json > gdbtest.out 2>&1 || bad=1; say "gdbtest: $(tail -1 gdbtest.out)"
say "kernel log: $(./vm.sh run "dmesg | grep -ciE 'BUG:|WARNING: |Oops|hung task|rcu.*stall|segfault'") faults"; touch $V/stop; wait $D; tail -1 vmd.log; exit $bad
