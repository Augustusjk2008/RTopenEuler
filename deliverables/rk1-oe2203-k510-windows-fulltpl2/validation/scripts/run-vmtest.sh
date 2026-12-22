#!/bin/bash
# run-vmtest.sh PROJECT: all functional tests of the template, split over two VMs; the first case deploys with the project's debug.ps1
cd "$(dirname "$0")" || exit 1; P=$1; rm -f vmtest-1.json vmtest-2.json
VM=vm ./vmtest.py vmtest-1.json deploy_and_run > vmtest-1.log 2>&1
for v in vm vm2; do VM=$v ./vm.sh run "date -s '$(date '+%F %T')' > /dev/null; rm -f /etc/mb_ddf/dds.ini"; done
VM=vm2 ./vm.sh run 'rm -rf /data/app; mkdir -p /data/app/lib'; VM=vm2 ./vm.sh put $P/build/aarch64/app/Release/rk1_app /data/app; VM=vm2 ./vm.sh put $P/libs/lib/libMB_DDF.so.1 /data/app/lib; VM=vm2 ./vm.sh run 'chmod +x /data/app/rk1_app'
for v in vm vm2; do VM=$v ./vm.sh run 'sha256sum /data/app/rk1_app /data/app/lib/libMB_DDF.so.1'; done
VM=vm ./vmtest.py vmtest-1.json kill9_while_segment_in_use realtime_threads_write_nothing watchdog_ends_a_stuck_program program_with_mbddf_1_1_0_running kill9_then_restart stop_time only_one_instance started_from_another_directory >> vmtest-1.log 2>&1 &
VM=vm2 ./vmtest.py vmtest-2.json signals other_processes monitor_killed_many_times terminal_stuck ordinary_user > vmtest-2.log 2>&1 &
wait; for v in vm vm2; do echo "$v kernel log: $(VM=$v ./vm.sh run "dmesg | grep -ciE 'BUG:|WARNING: |Oops|hung task|rcu.*stall|segfault'") faults"; done
